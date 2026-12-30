#include "scene.h"
#include "../world/area.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace dao::vita {
namespace {
using Matrix = gfx::Matrix;
using port::physics::Capsule;
using port::physics::creatureCapsule;

Vec3 xyz(const float *v) { return {v[0],v[1],v[2]}; }
Vec3 point(const Matrix &root, const float *v)
{
    return {root[0]*v[0]+root[4]*v[1]+root[12],root[1]*v[0]+root[5]*v[1]+root[13],v[2]+root[14]};
}

// The root has the ARE heading and translation. Each baked sample is
// model-local and already includes its parent nodes. Shortest-arc nlerp
// preserves rigid rotations at the display rate between clip samples.
Matrix modelMatrix(const Matrix &root, const dpl::Transform &a, const dpl::Transform &b, float t)
{
    float dot = 0;
    for (int i=0; i<4; ++i) dot += a.rotation[i]*b.rotation[i];
    const float sign = dot<0 ? -1.f : 1.f;
    float q[4], norm = 0;
    for (int i=0; i<4; ++i) {
        q[i] = (1-t)*a.rotation[i] + sign*t*b.rotation[i];
        norm += q[i]*q[i];
    }
    const float x=q[0], y=q[1], z=q[2], w=q[3], k=2.f/norm;
    const float scale = a.scale + t*(b.scale-a.scale);
    Matrix m{1-k*(y*y+z*z),k*(x*y+z*w),k*(x*z-y*w),0,
             k*(x*y-z*w),1-k*(x*x+z*z),k*(y*z+x*w),0,
             k*(x*z+y*w),k*(y*z-x*w),1-k*(x*x+y*y),0, 0,0,0,1};
    float p[3];
    for (int i=0; i<3; ++i) {
        p[i] = a.translation[i]+t*(b.translation[i]-a.translation[i]);
        const auto j = 4*i;
        const float u=m[j], v=m[j+1];
        m[j] = scale*(root[0]*u+root[4]*v);
        m[j+1] = scale*(root[1]*u+root[5]*v);
        m[j+2] *= scale;
    }
    const auto pos = point(root,p);
    m[12]=pos.x; m[13]=pos.y; m[14]=pos.z;
    return m;
}

collision::Shape doorShape(const Matrix &root, const dpl::Box &box)
{
    const auto m = modelMatrix(root,box.local,box.local,0);
    const auto s = box.local.scale;
    const auto axis = [&](unsigned j) { return Vec3{m[j]/s,m[j+1]/s,m[j+2]/s}; };
    collision::Shape shape;
    shape.kind = collision::Kind::box;
    // PhysicsObject::CreateActor and PhysicsActor::Create override the
    // authored collision group when the owning object is a placeable.
    shape.group = 8;
    shape.mask = box.mask;
    shape.local = {axis(0),axis(4),axis(8),{m[12]-root[12],m[13]-root[13],m[14]-root[14]}};
    shape.extents = {box.half[0]*s,box.half[1]*s,box.half[2]*s};
    return shape;
}

// A disabled shape cannot be queried by a sweep. Transform the proposed
// capsule axis into the closed box and minimize its squared distance to
// the box on each interval between slab crossings. No world edits needed.
bool occupied(const collision::Actor &actor, Vec3 feet, const Capsule &cap)
{
    for (const auto &shape : actor.shapes) {
        const auto &pose = shape.local;
        const auto &base = actor.pose.position;
        const Vec3 origin{feet.x-base.x-pose.position.x,feet.y-base.y-pose.position.y,
                          feet.z+cap.centerAboveFeet-base.z-pose.position.z};
        const auto &h = shape.extents;
        const Vec3 basis[]{pose.right,pose.forward,pose.up};
        const float half[]{h.x,h.y,h.z};
        const float span = cap.height*.5f;
        float p[3],d[3];
        std::array<float,8> split{-span,span};
        unsigned count = 2;
        for (unsigned i=0; i<3; ++i) {
            const auto &unit = basis[i];
            p[i] = unit.x*origin.x+unit.y*origin.y+unit.z*origin.z;
            d[i] = unit.z;
            if (d[i]!=0) for (float plane : {-half[i],half[i]}) {
                const float t = (plane-p[i])/d[i];
                // At most two cuts per axis. Keep them ordered while
                // inserting to avoid a general-purpose sort on ARM.
                if (t>-span && t<span) {
                    unsigned j = count++;
                    while (j && t<split[j-1]) {
                        split[j]=split[j-1];
                        --j;
                    }
                    split[j]=t;
                }
            }
        }
        for (unsigned j=1; j<count; ++j) {
            const float low=split[j-1], high=split[j], mid=(low+high)*.5f;
            float dd=0, dp=0;
            for (unsigned i=0; i<3; ++i) {
                const float v = p[i]+d[i]*mid;
                if (std::abs(v)<=half[i]) continue;
                dd += d[i]*d[i];
                dp += d[i]*(p[i]-std::copysign(half[i],v));
            }
            const float t = dd>0 ? std::clamp(-dp/dd,low,high) : mid;
            float squared = 0;
            for (unsigned i=0; i<3; ++i) {
                const float gap = std::max(0.f,std::abs(p[i]+d[i]*t)-half[i]);
                squared += gap*gap;
            }
            if (squared<cap.radius*cap.radius) return true;
        }
    }
    return false;
}
} // namespace

unsigned Scene::placeableIndex(unsigned record) const
{
    const auto &objects = assets.placeables.objects;
    const auto it = std::lower_bound(objects.begin(),objects.end(),record,
        [](const auto &o,unsigned key) { return o.record<key; });
    return it!=objects.end() && it->record==record ? unsigned(it-objects.begin()) : world::unknown;
}

bool Scene::hasPlaceable(unsigned record) const
{
    return placeableIndex(record)!=world::unknown;
}

bool Scene::interactionVisible(Vec3 start, Vec3 delta, unsigned record, unsigned targetSlot,
                               unsigned sourceSlot) const
{
    const auto self = sourceSlot<visitors.size() ? visitors[sourceSlot].body : collision::noBody;
    const auto hit = world->ray(start,delta,~0u,self);
    if (!hit) return true;
    const auto body = hit->info.body;
    if (body==collision::noBody) return false;
    if (targetSlot<visitors.size() && visitors[targetSlot].body==body) return true;
    const auto i = placeableIndex(record);
    return i!=world::unknown && placed[i].body==body;
}

std::vector<Vec3> Scene::placeableUsePoints(unsigned record) const
{
    const auto i = placeableIndex(record);
    std::vector<Vec3> points;
    if (i==world::unknown || !placed[i].current.active) return points;
    const auto &d = assets.placeables;
    const auto &m = d.models[d.objects[i].model];
    points.reserve(m.points);
    for (unsigned j=0; j<m.points; ++j) {
        const auto &p = d.points[m.firstPoint+j];
        const float local[]{p.x,p.y,p.z};
        const auto goal = point(placed[i].root,local);
        const auto floor = world->terrain(goal,port::physics::stepOffset,port::physics::stepOffset);
        if (floor) points.push_back(floor->point);
    }
    return points;
}

void Scene::installPlaceables(const world::Area *placements, const std::vector<unsigned> &nonBlocking)
{
    const auto &d = assets.placeables;
    if (d.objects.empty()) return;
    placed.resize(d.objects.size());
    PlaceableChanges changes;
    changes.reserve(placed.size());
    for (unsigned i=0; i<placed.size(); ++i) {
        auto &v = placed[i];
        const auto &o = d.objects[i];
        const auto &m = d.models[o.model];
        unsigned state = o.state;
        bool active = o.active;
        if (placements) {
            const auto &objects = placements->objects;
            const auto it = std::find_if(objects.begin(),objects.end(),
                                         [&](const auto &a){return a.record==o.record;});
            if (it==objects.end() || it->type!=world::Type::placeable || it->appearance!=m.appearance ||
                it->feet.x!=o.feet[0] || it->feet.y!=o.feet[1] || it->feet.z!=o.feet[2] ||
                std::abs(it->yaw-o.yaw)>.00001f)
                throw std::runtime_error("PLACEABLE OWNER MISMATCH");
            state = it->state;
            active = it->active;
        }
        // Apply destruction before validating the spawn against this body.
        const auto cleared=std::find(nonBlocking.begin(),nonBlocking.end(),o.record)!=nonBlocking.end();
        changes.push_back({o.record,state,active,cleared});
        const float s=std::sin(o.yaw), c=std::cos(o.yaw);
        v.root = {c,-s,0,0, s,c,0,0, 0,0,1,0, o.feet[0],o.feet[1],o.feet[2],1};
        if (m.boxes) {
            collision::Actor actor;
            actor.pose.position = xyz(o.feet);
            for (unsigned j=0; j<m.boxes; ++j)
                actor.shapes.push_back(doorShape(v.root,d.boxes[m.firstBox+j]));
            v.body = world->addDoor(actor);
        }
    }
    ResidentPlan occupants{};
    for (unsigned i=0; i<visitors.size(); ++i) occupants[i] = visitors[i].active;
    PlaceablePlan plan;
    unsigned record = world::unknown;
    if (!planPlaceables(changes,plan,&record) || !checkPlaceables(plan,occupants,nullptr,&record,true))
        throw std::runtime_error("BLOCKED PLACEABLE "+std::to_string(record));
    applyPlaceables(plan,false);
}

bool Scene::blocks(unsigned index, PlaceableState state) const
{
    if (state.clearCollision || !state.active || placed[index].body==collision::noBody) return false;
    const auto &d = assets.placeables;
    return d.track(d.models[d.objects[index].model],state.state,state.state).blocks!=0;
}

bool Scene::planPlaceables(const PlaceableChanges &changes, PlaceablePlan &target,
                            unsigned *refusedRecord) const
{
    const auto reject = [&](unsigned record) {
        if (refusedRecord) *refusedRecord = record;
        return false;
    };
    if (!changes.empty()) {
        target.reserve(placed.size());
        for (const auto &v : placed) target.push_back(v.current);
        for (const auto &command : changes) {
            const auto i = placeableIndex(command.record);
            if (i==world::unknown) return reject(command.record);
            if (command.active) target[i].active = *command.active;
            if (command.state) target[i].state = *command.state;
            target[i].clearCollision |= command.clearCollision;
        }
    }
    const auto &d = assets.placeables;
    for (unsigned i=0; i<target.size(); ++i) {
        const auto &o = d.objects[i];
        if (target[i].state>=d.models[o.model].states) return reject(o.record);
    }
    return true;
}

bool Scene::checkPlaceables(const PlaceablePlan &target, const ResidentPlan &residents,
                             unsigned *refusedResident, unsigned *refusedRecord, bool staging,
                             const PositionPlan *positions) const
{
    const auto reject = [&](unsigned record) {
        if (refusedRecord) *refusedRecord = record;
        return false;
    };
    const auto &d = assets.placeables;
    for (unsigned i=0; i<placed.size(); ++i) {
        const auto &v = placed[i];
        const auto &o = d.objects[i];
        const auto next = target.empty() ? v.current : target[i];
        if (!blocks(i,next)) continue;
        const bool closing = !blocks(i,v.current);
        const auto &actor = world->world().actor(v.body);
        if (closing) {
            const auto &h = assets.header;
            if (!controllerReleased(MotionActor::hero()) &&
                occupied(actor,world->feet(),creatureCapsule(h.height,h.radius,true)))
                return reject(o.record);
            if (!staging) for (unsigned slot=1; slot<partySize(); ++slot) {
                if (partyResident(slot)!=~0u || controllerReleased(MotionActor::party(slot))) continue;
                const auto &a = followerRecord(slot);
                if (occupied(actor,partyFeet(slot),creatureCapsule(a.height,a.radius,true)))
                    return reject(o.record);
            }
        }
        for (unsigned j=0; j<visitors.size(); ++j) {
            const auto &r = visitors[j];
            const bool moved = positions && (*positions)[j];
            if (!residents[j] || !needsController(j,positions) || (!closing && r.active && !moved)) continue;
            const auto &a = assets.population.residents[j].actor;
            const auto feet = moved ? (*positions)[j]->feet : xyz(r.model.data()+12);
            if (occupied(actor,feet,creatureCapsule(a.height,a.radius,r.partySlot!=0))) {
                if (refusedResident) *refusedResident = j;
                return reject(o.record);
            }
        }
    }
    return true;
}

void Scene::applyPlaceables(const PlaceablePlan &target, bool animate)
{
    for (unsigned i=0; i<target.size(); ++i) {
        auto &v = placed[i];
        const auto next = target[i];
        const bool change=next.state!=v.current.state || next.active!=v.current.active;
        if (!change && next.clearCollision==v.current.clearCollision) continue;
        if (blocks(i,v.current)!=blocks(i,next)) world->setPlacementActive(v.body,blocks(i,next));
        if (change) {
            v.from = animate && v.current.active && next.active ? v.current.state : next.state;
            v.started = ticks;
        }
        v.current = next;
    }
}

bool Scene::planPositions(const ResidentPositions &requests, const ResidentChanges &actors,
                           const PlaceablePlan &objects, PositionPlan &positions,
                           unsigned *refused, bool requireLast) const
{
    if (requests.empty()) return true;
    const auto reject = [&](unsigned index) {
        if (refused) *refused = index;
        return false;
    };
    ResidentPlan active{};
    for (unsigned i=0; i<visitors.size(); ++i) active[i] = visitors[i].active;
    for (const auto &[index,enabled] : actors) {
        if (index>=visitors.size()) return reject(index);
        active[index] = enabled;
    }
    for (const auto &request : requests) {
        const auto index = request.index;
        auto feet = request.feet;
        if (index>=visitors.size() || !visitors[index].supported() ||
            !std::isfinite(feet.x) || !std::isfinite(feet.y) || !std::isfinite(feet.z) ||
            (request.yaw && !std::isfinite(*request.yaw))) return reject(index);
        if (request.search) {
            const auto &v = visitors[index];
            const auto &a = assets.population.residents[index].actor;
            const auto cap = creatureCapsule(a.height,a.radius,v.partySlot!=0);
            const auto leader = world->feet();
            if (v.partySlot && std::hypot(feet.x-leader.x,feet.y-leader.y)<.1f) {
                // PartyFollow::s_arrivalFormation, oriented relative to
                // the controlled actor, keeping this follower's flank.
                const float c = std::cos(facing), s = std::sin(facing);
                const auto &member = followers[v.partySlot-1];
                const float flank = member.side.x*c-member.side.y*s<0 ? -1.f : 1.f;
                const float side = member.centerTrack ? 0.f : flank;
                const float back = member.centerTrack ? 1.f : .5f;
                feet = {leader.x+c*side-s*back,leader.y-s*side-c*back,leader.z};
            }
            const auto available = [&](Vec3 candidate) {
                if (!clearOfActors(index,candidate,active,&positions)) return false;
                for (unsigned i=0; i<placed.size(); ++i) {
                    const auto next = objects.empty() ? placed[i].current : objects[i];
                    if (blocks(i,next) && occupied(world->world().actor(placed[i].body),candidate,cap))
                        return false;
                }
                return true;
            };
            const auto p = world->safePosition(feet,cap,assets.placeables.navigation,v.prone,available);
            if (!p) {
                // SETPOSITION silently preserves the previous pose on a
                // failed search. Preview must distinguish a miss from a
                // successful relocation to the same position.
                if (requireLast && &request==&requests.back()) return false;
                continue;
            }
            feet = *p;
        }
        auto &next = positions[index];
        const auto heading = !request.yaw && next ? next->yaw : request.yaw;
        next = PlannedPosition{feet,heading};
    }
    return true;
}

std::optional<Vec3> Scene::resolveResidentPosition(const ResidentPosition &request,
                                                    const ResidentPositions &pending) const
{
    auto requests = pending;
    requests.push_back(request);
    PositionPlan positions{};
    if (!planPositions(requests,{},{},positions,nullptr,true)) return {};
    return positions[request.index]->feet;
}

bool Scene::canSetResidentPositions(const ResidentPositions &positions, unsigned *refused) const
{
    return canApplyChanges({},{},refused,nullptr,positions);
}

bool Scene::setResidentPositions(const ResidentPositions &positions, unsigned *refused)
{
    return applyChanges({},{},refused,nullptr,positions);
}

bool Scene::wakeResident(unsigned index)
{
    return applyChanges({},{},nullptr,nullptr,{},{index});
}

bool Scene::planWakes(const ResidentWakes &wakes, PositionPlan &positions, unsigned *refused) const
{
    const auto reject = [&](unsigned index) {
        if (refused) *refused = index;
        return false;
    };
    for (const auto index : wakes) {
        if (index>=visitors.size() || !visitors[index].simulated) return reject(index);
        const auto &v = visitors[index];
        if (!v.prone) continue;
        const auto slot = motionSlot(MotionActor::resident(index));
        if (slot>=playback.size() || playback[slot].standingIdle==world::unknown)
            return reject(index);
        auto &next = positions[index];
        const auto origin = next ? next->feet : xyz(v.model.data()+12);
        const auto &a = assets.population.residents[index].actor;
        const auto cap = creatureCapsule(a.height,a.radius,false);
        // An empty grid checks the exact position without a nearby search.
        // Only the static world is consulted here. Door and actor clearance
        // use the final batch below, including the other waking controllers.
        const auto feet = world->safePosition(origin,cap,{},false,[](Vec3) { return true; });
        if (!feet || std::abs(feet->z-origin.z)>port::physics::stepOffset) return reject(index);
        const auto heading = next ? next->yaw : std::optional<float>{};
        next = PlannedPosition{*feet,heading,true};
    }
    return true;
}

bool Scene::planChanges(const ResidentChanges &actors, const PlaceableChanges &objects,
                         const ResidentPositions &requests, const ResidentWakes &wakes, ResidentPlan &residents,
                         PlaceablePlan &props, PositionPlan &positions,
                         unsigned *refusedResident, unsigned *refusedRecord) const
{
    return planPlaceables(objects,props,refusedRecord) &&
           planPositions(requests,actors,props,positions,refusedResident) &&
           planWakes(wakes,positions,refusedResident) &&
           planResidents(actors.data(),actors.size(),residents,refusedResident,true,&positions) &&
           checkPlaceables(props,residents,refusedResident,refusedRecord,false,&positions);
}

bool Scene::canApplyChanges(const ResidentChanges &actors, const PlaceableChanges &objects,
                            unsigned *refusedResident, unsigned *refusedRecord,
                            const ResidentPositions &requests, const ResidentWakes &wakes) const
{
    ResidentPlan residents{};
    PlaceablePlan props;
    PositionPlan positions{};
    return planChanges(actors,objects,requests,wakes,residents,props,positions,refusedResident,refusedRecord);
}

bool Scene::applyChanges(const ResidentChanges &actors, const PlaceableChanges &objects,
                         unsigned *refusedResident, unsigned *refusedRecord,
                         const ResidentPositions &requests, const ResidentWakes &wakes)
{
    ResidentPlan residents{};
    PlaceablePlan props;
    PositionPlan positions{};
    if (!planChanges(actors,objects,requests,wakes,residents,props,positions,refusedResident,refusedRecord))
        return false;
    // Allocate personal motion buffers before mutating collision or poses.
    for (const auto index : wakes) prepareMotion(motionSlot(MotionActor::resident(index)));
    if (!requests.empty() || !wakes.empty()) applyPositions(positions,residents);
    applyResidents(residents,true);
    applyPlaceables(props,true);
    return true;
}

bool Scene::setPlaceableState(unsigned record, unsigned state)
{
    return applyChanges({},{{record,state,{}}});
}

bool Scene::setPlaceableActive(unsigned record, bool active)
{
    return applyChanges({},{{record,{},active}});
}

Matrix Scene::placeableModel(unsigned index, unsigned instance, float fraction) const
{
    const auto &v = placed[index];
    const auto &d = assets.placeables;
    const auto &o = d.objects[index];
    const auto &m = d.models[o.model];
    const auto state = v.current.state;
    const auto &track = d.track(m,v.from,state);
    const auto part = instance-o.firstInstance;
    // World simulation runs at 30 Hz. Presentation interpolation must not
    // advance a door on a redraw or change when its blocker is removed.
    const float age = std::max(0.f,float(ticks-v.started)-1.f+std::clamp(fraction,0.f,1.f));
    if (track.frames>1 && age<track.seconds*30.f) {
        const float sample = age/(track.seconds*30.f)*(track.frames-1);
        const unsigned frame = std::min(unsigned(sample),track.frames-2);
        const auto a = track.firstSample+frame*m.parts+part;
        return modelMatrix(v.root,d.samples[a],d.samples[a+m.parts],sample-frame);
    }
    const auto &rest = d.samples[d.track(m,state,state).firstSample+part];
    return modelMatrix(v.root,rest,rest,0.f);
}
} // namespace dao::vita
