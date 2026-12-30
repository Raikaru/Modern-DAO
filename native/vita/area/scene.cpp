#include "scene.h"
#include "actor_bindings.h"
#include "simd/simd.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <stdexcept>

namespace dao::vita {
namespace {
constexpr float pi = 3.14159265f, tickSeconds = 1.f / 30;
using Matrix = gfx::Matrix;
using Plane = std::array<float,4>;

Vec3 vec(const float *v) { return {v[0], v[1], v[2]}; }
Vec3 add(Vec3 a, Vec3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
Vec3 mul(Vec3 v, float s) { return {v.x*s, v.y*s, v.z*s}; }
Vec3 sub(Vec3 a, Vec3 b) { return add(a, mul(b, -1)); }
float dot(Vec3 u, Vec3 v) { return u.x*v.x + u.y*v.y + u.z*v.z; }
float length(Vec3 v) { return std::sqrt(dot(v,v)); }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
float unit(float f) { return std::clamp(f, 0.f, 1.f); }

std::optional<float> bearing(Vec3 source, Vec3 target)
{
    const auto d = sub(target,source);
    if (!std::isfinite(d.x) || !std::isfinite(d.y) || !std::isfinite(d.z) ||
        (d.x==0 && d.y==0)) return {};
    return std::atan2(d.x,d.y);
}

GroundContact contact(Vec3 feet, const std::optional<collision::Hit> &ground, float radius)
{
    if (!ground || ground->normal.z < .5f ||
        std::abs(ground->point.z-feet.z) > port::physics::stepOffset) return {};
    const auto p = ground->point, n = ground->normal;
    return {{p.x,p.y,p.z},{n.x,n.y,n.z},std::clamp(1.25f*radius,.32f,.56f),.39f};
}

std::uint32_t color(const float *rgb)
{
    auto channel = [](float v) { return std::uint32_t(255 * unit(v) + .5f); };
    return channel(rgb[0]) | (channel(rgb[1]) << 8) | (channel(rgb[2]) << 16) | 0xff000000u;
}

Matrix multiply(const Matrix &a, const Matrix &b)
{
    Matrix r{};
    for (int col = 0; col < 16; col += 4)
        for (int k = 0; k < 4; ++k)
            for (int row = 0; row < 4; ++row) r[col+row] += a[4*k+row] * b[col+k];
    return r;
}

Matrix place(Vec3 p, float angle)
{
    const float s = std::sin(angle), c = std::cos(angle);
    return {c,-s,0,0, s,c,0,0, 0,0,1,0, p.x,p.y,p.z,1};
}

// A held prone clip can extend a full body length across a hillside.
// Keep its authored horizontal bearing and put the local XY plane on
// the supporting triangle. Standing actors always use the upright basis.
Matrix onSlope(Vec3 p, float angle, const GroundContact &ground)
{
    if (!ground.radius) return place(p,angle);
    const auto up = vec(ground.normal);
    const float s = std::sin(angle), c = std::cos(angle);
    const Vec3 tangent{s,c,-(s*up.x+c*up.y)/up.z};
    const auto forward = mul(tangent,1.f/length(tangent));
    const auto right = cross(forward,up);
    return {right.x,right.y,right.z,0, forward.x,forward.y,forward.z,0,
            up.x,up.y,up.z,0, p.x,p.y,p.z,1};
}

Matrix cameraMatrix(Vec3 origin, Vec3 right, Vec3 forward, float aspect)
{
    constexpr float near = .055f, far = 230.f;
    const float sy = 1.f/std::tan(57.f * pi / 360), z = far/(far-near);
    const auto x = mul(right, sy/aspect);
    const auto y = mul(cross(right, forward), -sy);
    return {x.x,y.x,z*forward.x,forward.x, x.y,y.y,z*forward.y,forward.y,
            x.z,y.z,z*forward.z,forward.z, -dot(x,origin),-dot(y,origin),
            -z*(dot(forward,origin)+near),-dot(forward,origin)};
}

struct Frustum {
    std::array<Plane,6> planes{};
    explicit Frustum(const Matrix &m)
    {
        for (int j = 0; j < 4; ++j) {
            const auto *v = m.data() + j * 4;
            planes[0][j] = v[3] + v[0];
            planes[1][j] = v[3] - v[0];
            planes[2][j] = v[3] + v[1];
            planes[3][j] = v[3] - v[1];
            planes[4][j] = v[2];
            planes[5][j] = v[3] - v[2];
        }
        for (auto &p : planes) {
            const float scale = 1.f/length(vec(p.data()));
            for (auto &x : p) x *= scale;
        }
    }

    bool outside(Vec3 center, float radius) const
    {
        for (const auto &p : planes)
            if (dot(vec(p.data()),center) + p[3] < -radius - .01f) return true;
        return false;
    }
};

} // namespace

Scene::Scene(AssetPack pack, Renderer &renderer, unsigned maxActors, const world::Area *placements)
    : Scene(std::move(pack),maxActors,placements)
{
    upload(renderer);
}

Scene::Scene(AssetPack pack, unsigned maxActors, const world::Area *placements,
             const std::vector<unsigned> &nonBlocking)
    : assets(std::move(pack)), world(assets.makePhysics()), actorLimit(maxActors)
{
    // The QA zero-actor mode remains a solo rendering baseline. A
    // positive resident rig cap never drops members of a saved party.
    if (!assets.partySize() || assets.arrivalPartySize()>PartyRoster::capacity ||
        (!actorLimit && !assets.arrivals.empty()))
        throw std::runtime_error("INVALID PARTY SIZE");
    if (actorLimit) followers.resize(assets.partySize()-1);
    avatar.resize(assets.meshes.size());
    populate(placements);
    installPlaceables(placements,nonBlocking);
    for (auto index : recruits) {
        auto &v = visitors.at(index);
        v.active = true;
        v.partySlot = partySize();
        followers.emplace_back();
    }
    partition();
    pose.resize(assets.header.bones);
#ifdef DAO_AREA_WALK_CACHE_MIB
    std::size_t budget = DAO_AREA_WALK_CACHE_MIB*1024u*1024u;
#endif
    for (std::size_t i = 0; i < assets.meshes.size(); ++i) {
        const auto &m = assets.meshes[i];
        if (m.firstSkin == noSkin) continue;
        auto &a = avatar[i];
        const auto *start = assets.vertices.data() + m.firstVertex;
        a.bind.assign(start, assets.skins.data() + m.firstSkin, m.vertexCount);
        a.result.assign(start, start + m.vertexCount);
#ifdef DAO_AREA_WALK_CACHE_MIB
        if (a.resident<0 && assets.partySlot(unsigned(i))<partySize()) {
            const auto &h = assets.header;
            const auto range = assets.bonesFor(unsigned(i));
            budget -= a.walk.build(start,assets.skins.data()+m.firstSkin,m.vertexCount,
                                   assets.palettes.data()+range.first,h.frames,h.bones,range.count,budget);
        }
#endif
    }
    initMotions();
    paths.resize(playback.size());
    for (auto index : recruits) {
        const auto slot = motionSlot(MotionActor::resident(index));
        if (slot<playback.size() && playback[slot].walk!=~0u) prepareMotion(slot);
    }
#ifdef DAO_AREA_PARALLEL_SKINNING
    if (assets.hasCompanion() && hasCompanion()) {
        // Validation guarantees distinct player and companion meshes.
        // All storage addressed here stays fixed for the entire scene.
        std::vector<skinning::Pair::Part> parts;
        parts.reserve(partyParts[0].size() + partyParts[1].size());
        for (unsigned slot=0; slot<2; ++slot) {
            for (const auto index : partyParts[slot]) {
                const auto i = assets.instances[index].mesh;
                auto &anim = avatar[i];
                if (anim.bind.empty()) continue;
                parts.push_back({&anim.bind, anim.result.data(), &anim.revision});
#ifdef DAO_AREA_WALK_CACHE_MIB
                parts.back().walk = &anim.walk;
                parts.back().companion = slot==1;
#endif
            }
        }
        partySkinning = skinning::Pair::create(std::move(parts));
    }
#endif
    opaque.reserve(drawSlots);
    alpha.reserve(drawSlots);
    reset();
}

WalkCacheStats Scene::walkCacheStats() const
{
    // An immutable per-mesh choice is made at load. A revision is
    // published exactly once after each serial or worker mesh update.
    // Repeated displays and one-shot action streams never advance it.
    WalkCacheStats stats;
    for (unsigned slot=0; slot<partySize(); ++slot) {
        for (const auto index : partyParts[slot]) {
            const auto &part = avatar[assets.instances[index].mesh];
            if (part.bind.empty()) continue;
            ++stats.eligible;
#ifdef DAO_AREA_WALK_CACHE_MIB
            if (part.walk.size()) {
                ++stats.meshes;
                stats.bytes += part.walk.bytes();
                stats.hits += part.revision;
                continue;
            }
#endif
            stats.misses += part.revision;
        }
    }
    return stats;
}

void Scene::upload(Renderer &renderer)
{
    if (assets.vertices.empty()) throw std::logic_error("SCENE ALREADY UPLOADED");
    renderer.upload(assets.upload());
    assets.discardStaging();
}

void Scene::partition()
{
    // Use conservative spheres around 16-unit cells. Oversized background
    // geometry gets its own cell so it cannot keep a whole region visible.
    std::map<std::pair<int,int>, std::size_t> grid;
    for (unsigned j = 0; j < assets.instances.size(); ++j) {
        const auto &obj = assets.instances[j];
        if (assets.meshes[obj.mesh].flags & placeable) continue;
        if (assets.meshes[obj.mesh].flags & player) {
            const int index = avatar[obj.mesh].resident;
            if (index >= 0) visitors[index].parts.push_back(j);
            else partyParts.at(assets.partySlot(obj.mesh)).push_back(j);
            continue;
        }
        const auto p = vec(obj.center);
        const auto key = std::make_pair(int(std::floor(p.x/16)), int(std::floor(p.y/16)));
        const auto slot = obj.radius > 24 ? cells.size() : grid.emplace(key, cells.size()).first->second;
        if (slot == cells.size()) cells.push_back({p, 0, {}});
        auto &cell = cells[slot];
        cell.radius = std::max(cell.radius, length(sub(p,cell.center)) + obj.radius);
        cell.objects.push_back(j);
    }
    drawSlots = unsigned(assets.instances.size());
    for (const auto &a : assets.placeables.actors) {
        const auto parts = visitors.at(a.rig).parts.size();
        if (drawSlots>32768 || parts>32768-drawSlots)
            throw std::runtime_error("TOO MANY SHARED ACTOR DRAWS");
        drawSlots += unsigned(parts);
    }
}

void Scene::reset()
{
    focus=0;
    if (!world->snap(vec(assets.header.spawn))) throw std::runtime_error("SPAWN NO LONGER CLEAR");
    yaw = facing = assets.header.yaw;
    pitch = -.21f;
    distance = partyParts[0].empty() ? 0.f : 3.35f;
    cycles = {};
#ifdef DAO_AREA_INTERPOLATED_POSES
    previousCycles = displayedCycles = {};
#endif
    counts = {};
    partyMoved = {};
    partyTurn = {};
    for (auto &v : visitors) v.pending = v.pendingMove = v.changed = v.moved = false;
    ticks = lastIdleUpdate = 0;
    for (auto &path : paths) path.reset();
    for (auto &action : playback) {
        action.track = ~0u;
        action.alternate = false;
        action.stood = 0;
        action.holds = 0;
        action.heldTrack.reset();
    }
    for (auto &object : placed) object.from = object.current.state;
    messageTime = 0;
    updateCamera(true);
    facing = yaw;
    animate(cycles[0],0);
    for (unsigned i=0; i<followers.size(); ++i) {
        const auto &record = followerRecord(i+1);
        auto &ally = followers[i];
        const auto recruit = partyResident(i+1);
        const bool arrival = assets.waypointArrival || (recruit!=~0u && !assets.arrivals.empty());
        ally.reset(*world,record,assets.header.radius,yaw,arrival,{followers.data(),i});
        followerGround[i] = contact(ally.feet(),world->terrain(ally.feet()),record.radius);
        if (recruit!=~0u) {
            followResident(i+1,false);
            visitors[recruit].changed = false;
        }
        animate(cycles[i+1],i+1);
    }
    std::array<bool,ScenePopulation::capacity> sampled{};
    for (unsigned i = 0; i < visitors.size(); ++i) {
        const auto rig = assets.rigFor(i);
        if (visitors[i].active && !sampled[rig]) {
            sampleResident(rig);
            sampled[rig] = true;
        }
    }
    previous = currentView();
}

void Scene::tick(Input input, Physics::Clock clock, float movementRate)
{
    lastPhysics = 0;
    if (input.reset) { reset(); return; }
    previous = currentView();
    ++ticks;
    for (auto &v : visitors) {
        if (v.partySlot) continue;
        v.changed = std::exchange(v.pending,false);
        if (v.pendingMove && (!v.moved || v.running!=v.pendingRun)) v.movementStart = ticks-1;
        v.running = v.pendingRun;
        v.moved = std::exchange(v.pendingMove,false);
    }
    for (auto &action : playback) {
        if (action.heldTrack) {
            ++action.started;
            ++action.stood;
        }
        else if (action.track!=~0u && !action.loop && float(ticks-action.started-1)>=30.f*action.seconds)
            action.track = ~0u;
    }
    if (messageTime) --messageTime;
    yaw = std::remainder(yaw + input.lookX * 2.5f*tickSeconds, 2*pi);
    pitch = std::clamp(pitch + input.lookY * 1.75f*tickSeconds, -1.22f, .72f);
    if (!partyParts[0].empty()) distance = std::clamp(distance + input.zoom*4*tickSeconds, .6f, 7.f);
    const bool stationary = poseHeld(MotionActor::hero()) || controllerReleased(MotionActor::hero());
    const float magnitude = stationary ? 0.f : std::hypot(input.right, input.forward);
    float stride = 0;
    const auto start = clock ? clock() : 0;
    auto turn=[&](float angle) {
        facing += std::clamp(std::remainder(angle-facing, 2*pi), -.48f, .48f);
    };
    if (magnitude > .001f) {
        const float angle = std::atan2(input.right, input.forward) + yaw;
        turn(angle);
        // Apply the actor rate after normalizing the input. Faster actors
        // still traverse each collision slice at the ordinary spatial step.
        const float travel = std::min(1.f, magnitude) * walkSpeed * tickSeconds * std::max(0.f,movementRate);
        if (!(travel / .0625f < float(std::numeric_limits<int>::max())))
            throw std::runtime_error("Invalid player movement rate");
        const int slices = std::max(1, int(std::ceil(travel / .0625f)));
        const float dx = std::sin(angle)*travel/slices, dy = std::cos(angle)*travel/slices;
        for (int i = 0; i < slices; ++i) {
            const Vec3 before = world->feet();
            const auto step = world->move(dx,dy);
            ++counts.moves;
            counts.blocked += step.side || !step.accepted;
            if (!step.accepted) break;
            stride += std::hypot(step.feet.x-before.x, step.feet.y-before.y);
        }
    } else if (!stationary && input.face && std::isfinite(*input.face)) turn(*input.face);
    counts.travelled += stride;
    std::array<float,PartyRoster::capacity> travel{stride};
    if (input.order && hasCompanion()) {
        for (auto &ally : followers) ally.toggle();
        std::snprintf(notice,sizeof(notice),"%s",companion().waiting() ? "PARTY  WAIT HERE" : "PARTY  FOLLOW");
        messageTime = 75;
    }
    for (unsigned i=0; i<followers.size(); ++i) {
        auto &ally = followers[i];
        if (poseHeld(MotionActor::party(i+1)) || controllerReleased(MotionActor::party(i+1))) {
            if (partyResident(i+1)!=~0u) followResident(i+1,false);
            continue;
        }
        if (const auto &cmd = ally.command)
            previous.followers[i] = {cmd->origin,cmd->yaw,followerGround[i]};
        const auto member = ally.tick(*world,{followers.data(),unsigned(followers.size())});
        travel[i+1] = member.travelled;
        if (const auto turn = std::exchange(partyTurn[i+1],{}); turn && member.travelled<=.001f)
            ally.face(*turn);
        if (partyResident(i+1)!=~0u)
            followResident(i+1,member.travelled>.001f,member.run);
        else if (member.moves)
            followerGround[i] = contact(ally.feet(),world->terrain(ally.feet()),followerRecord(i+1).radius);
        counts.companionMoves += member.moves;
        counts.companionBlocked += member.blocked;
        counts.companionTravelled += member.travelled;
    }
    for (unsigned i=0; i<partySize(); ++i) partyMoved[i] = travel[i]>.001f;
    updateCamera();
    if (input.inspect) inspect();
    if (clock) lastPhysics = clock() - start;
#ifdef DAO_AREA_INTERPOLATED_POSES
    // Gameplay owns only the two endpoint clocks. Defer skinning until
    // prepare(), avoiding two full pose evaluations on a simulation frame.
    previousCycles = cycles;
    for (unsigned i=0; i<partySize(); ++i)
        if (!poseHeld(MotionActor::party(i))) cycles[i].advance(travel[i],assets.header);
#else
    PartyMask moved{};
    for (unsigned i=0; i<partySize(); ++i)
        if (!poseHeld(MotionActor::party(i))) moved[i] = cycles[i].advance(travel[i],assets.header);
    updatePartyPose(cycles,moved);
#endif
}

void Scene::updatePartyPose(const PartyCycles &poses, const PartyMask &moved)
{
    for (unsigned i=2; i<partySize(); ++i)
        if (moved[i]) animate(poses[i],i);
#ifdef DAO_AREA_PARALLEL_SKINNING
    if (moved[0] && moved[1] && partySkinning) {
        // The NEON kernel transposes the shared moving-party palette.
        // Finish both playheads before either thread starts reading it.
        const unsigned bones = assets.partyBones();
        samplePalette(poses[0], 0, assets.member.firstBone);
        samplePalette(poses[1], assets.member.firstBone, bones);
        partySkinning->update(pose.data(), bones, usingNeon(),
                              poses[0].phase(assets.header),poses[1].phase(assets.header));
        return;
    }
#endif
    if (moved[0]) animate(poses[0],0);
    if (moved[1]) animate(poses[1],1);
}

#ifdef DAO_AREA_INTERPOLATED_POSES
void Scene::renderPartyPose(float fraction, const PartyMask &visible)
{
    if (!assets.header.bones) return;
    const auto sample = [&](Cycle start, Cycle end) {
        if (fraction <= 0) return start;
        if (fraction >= 1) return end;
        // Walk clocks always advance with accepted planar distance, even
        // while the controller turns. Interpolate through a loop boundary.
        const float period = float(assets.header.frames-1);
        float delta = end.walk-start.walk;
        if (delta < 0) delta += period;
        float phase = start.walk + fraction*delta;
        if (phase >= period) phase -= period;
        return Cycle{phase,start.blend+fraction*(end.blend-start.blend)};
    };
    const auto changed = [](Cycle a, Cycle b) {
        return a.blend != b.blend || (b.blend > 0 && a.walk != b.walk);
    };
    PartyMask moved{};
    for (unsigned i=0; i<partySize(); ++i) if (visible[i]) {
        const auto current = sample(previousCycles[i],cycles[i]);
        moved[i] = changed(displayedCycles[i],current);
        displayedCycles[i] = current;
    }
    updatePartyPose(displayedCycles,moved);
}
#endif

void Scene::focusParty(unsigned slot)
{
    if (slot>=partySize()) throw std::out_of_range("Party focus");
    if (slot==focus) return;
    focus=slot;
    updateCamera();
    previous=currentView();
}

void Scene::updateCamera(bool findClearView)
{
    const float c = std::cos(pitch);
    if (focus>=partySize()) focus=0;
    const auto center=partyFeet(focus);
    const auto height=focus ? followerRecord(focus).height : assets.header.height;
    const auto target = add(center, {0,0,height*.67f});
    const auto direction = [&](float angle) {
        return Vec3{std::sin(angle)*c, std::cos(angle)*c, std::sin(pitch)};
    };
    const auto space = [&](float angle) {
        const auto obstacle = world->ray(target, mul(direction(angle), -distance));
        return obstacle ? std::clamp(obstacle->distance - .16f, .04f, distance) : distance;
    };
    float back = distance > 0 ? space(yaw) : 0;
    // On arrival only, avoid framing the player against a wall. Preserve
    // the user's look direction when a wall closes in during traversal.
    if (findClearView && back < 2.f && distance > 0) {
        const float initial = yaw;
        for (int i = 1; i <= 24 && back < distance-.1f; ++i) {
            const float angle = std::remainder(initial + (i%2 ? 1 : -1)*((i+1)/2)*pi/12, 2*pi);
            const float room = space(angle);
            if (room > back) { yaw = angle; back = room; }
        }
    }
    ahead = direction(yaw);
    firstPerson = back < (firstPerson && !findClearView ? 1.f : .8f);
    eye = firstPerson ? add(center, {0,0,height*.93f}) :
                        sub(target, mul(ahead, back));

    // Overlapping room bounds are common in indoor layouts. Only reject
    // rooms when the floor supplies a known visibility set.
    const auto feet = center;
    if (findClearView || focus || length(sub(feet,lastRoomCheck)) > .001f) {
        lastRoomCheck = feet;
        visibleRooms = ~0u;
        const auto floor = world->terrain(feet);
        const auto leader=world->feet();
        leaderGround = contact(leader,focus?world->terrain(leader):floor,assets.header.radius);
        if (floor)
            for (const auto &r : assets.rooms)
                if (r.id == int(floor->roomId)) { visibleRooms = r.visibleMask; break; }
    }
}

void Scene::inspect()
{
    const Vec3 origin = add(world->feet(), {0,0,assets.header.height*.68f});
    const auto hit = world->ray(origin, mul(ahead, 6.f));
    if (!hit) std::snprintf(notice, sizeof(notice), "NO SURFACE IN REACH");
    else if (std::any_of(visitors.begin(),visitors.end(),[&](const Visitor &v) {
        return v.body != collision::noBody && hit->info.body == v.body;
    })) std::snprintf(notice,sizeof(notice),"RESIDENT   %.1F M",double(hit->distance));
    else std::snprintf(notice, sizeof(notice), "RANGE %.1F M  MATERIAL %d  ROOM %d",
                       double(hit->distance), int(hit->soundMaterial), int(hit->roomId));
    messageTime = 100;
}

bool Scene::Cycle::advance(float stride, const Header &h)
{
    // Advance by accepted travel. At the clip's source rate, a planted foot
    // moves backwards by about 1.4 metres per second.
    if (h.frames > 1) walk = std::fmod(walk + stride*h.fps/1.4f,float(h.frames-1));
    const float previous = blend;
    blend = unit(blend + (stride > .001f ? .25f : -.25f));
    return previous > 0 || blend > 0;
}

void Scene::animate(const Cycle &cycle, unsigned slot)
{
    if (partyParts[slot].empty()) return;
    const auto &h = assets.header;
    if (!h.bones) return;
    if (slot>=2) {
        const auto range = assets.bonesFor(assets.follower(slot).firstMesh);
        poseParts(cycle,partyParts[slot],range.first,range.first+range.count,true);
        return;
    }
    const auto partyEnd = assets.partyBones();
    const unsigned split = assets.hasCompanion() ? assets.member.firstBone : partyEnd;
    poseParts(cycle,partyParts[slot],slot ? split : 0,slot ? partyEnd : split,false);
}

skinning::WalkPhase Scene::Cycle::phase(const Header &h) const
{
    const unsigned a = h.frames > 1 ? unsigned(walk)+1 : 0;
    const unsigned b = a+1 < h.frames ? a+1 : a ? 1 : 0;
    return {a,b,walk-std::floor(walk),blend};
}

void Scene::samplePalette(const Cycle &cycle, unsigned first, unsigned end)
{
    const auto &h = assets.header;
    const auto [a,b,t,blend] = cycle.phase(h);
    for (unsigned k = first; k < end; ++k) {
        const auto *pal = assets.palettes.data() + k;
        const auto *u = pal[a * h.bones].m, *v = pal[b * h.bones].m;
        for (int n = 0; n < 12; ++n) {
            const float rest = pal->m[n];
            pose[k].m[n] = rest + blend * (u[n] + t*(v[n]-u[n]) - rest);
        }
    }
}

void Scene::poseParts(const Cycle &cycle, const std::vector<unsigned> &parts,
                      unsigned first, unsigned end, bool local)
{
    samplePalette(cycle, first, end);
    const auto boneCount = local ? end-first : assets.partyBones();
    for (const auto index : parts) {
        const auto i = assets.instances[index].mesh;
        auto &anim = avatar[i];
        if (anim.bind.empty()) continue;
#ifdef DAO_AREA_WALK_CACHE_MIB
        if (!anim.walk.sample(anim.result.data(),cycle.phase(assets.header),usingNeon()))
#endif
            anim.bind.update(anim.result.data(), pose.data()+(local ? first : 0), boneCount, usingNeon());
        if (!++anim.revision) ++anim.revision;
    }
}

void Scene::populate(const world::Area *placements)
{
    const auto &pop = assets.population;
    std::array<const world::Object *,ScenePopulation::capacity> bound{};
    if (placements && pop.count) {
        // Read the matching world only while staging. The scene never
        // retains a pointer to the transition's temporary placement data.
        for (unsigned i=0; i<placements->objects.size(); ++i) {
            const auto index = placedResidentFor(*placements,i,pop);
            if (index!=world::unknown) bound[index] = &placements->objects[i];
        }
        // The current world can carry activity and positions restored
        // from a save. Both ends of a shared placement must still match
        // the records and template that supplied this rig.
        for (unsigned i=assets.rigCount(); i<pop.count; ++i) {
            const auto &a = assets.placeables.actors[i-assets.rigCount()];
            const auto *source = bound[a.rig];
            const auto *dest = bound[i];
            if (!source || !dest || source->record!=a.sourceRecord || dest->record!=a.record ||
                !world::equal(placements->text(source->resource),placements->text(dest->resource)) ||
                startsProne(*placements,*source)!=startsProne(*placements,*dest))
                throw std::runtime_error("SHARED ACTOR OWNER MISMATCH");
        }
    }
    for (unsigned i=assets.encounterStart(); i<assets.rigCount(); ++i) {
        const auto &guest = assets.encounters[i-assets.encounterStart()];
        const auto *o = bound[i];
        if (!placements || !o || o->record!=guest.sourceRecord)
            throw std::runtime_error("ENCOUNTER ACTOR RECORD MISMATCH");
        const auto local = placedActorResource(assets.campaignArea,o->record);
        if (guest.resource!=local &&
            (guest.resource!=templateActorResource(placements->text(o->tag)) ||
             placements->unique(world::Type::creature,placements->text(o->tag))!=o ||
             startsProne(*placements,*o)))
            throw std::runtime_error("ENCOUNTER ACTOR RECORD MISMATCH");
    }
    // Reuse the original resident slot on a return trip. An area without
    // that placement has a separate travelling rig from the source ARE.
    std::array<bool,ScenePopulation::capacity> travelling{};
    for (unsigned n=0; n<assets.arrivals.size(); ++n) {
        const auto &guest = assets.arrivals[n];
        unsigned slot = assets.areaRigs()+n;
        if (placements) {
            const auto tag = std::string_view(guest.resource).substr(3);
            const auto *object = placements->unique(world::Type::creature,tag);
            if (guest.sourceRecord!=world::unknown && (!object || object->record!=guest.sourceRecord))
                throw std::runtime_error("TRAVELLING ACTOR RECORD MISMATCH");
            if (object) {
                for (unsigned i=0; i<pop.count; ++i)
                    if (bound[i]==object) slot = i;
            }
        }
        if (travelling[slot]) throw std::runtime_error("DUPLICATE RECRUIT");
        travelling[slot] = true;
        recruits.push_back(slot);
    }
    std::array<ResidentChange,ScenePopulation::capacity> initial{};
    unsigned count = 0;
    visitors.resize(pop.count);
    for (unsigned i = 0; i < pop.count; ++i) {
        const auto &a = pop.residents[i].actor;
        const auto rig = assets.rigFor(i);
        if (i==rig) {
            const unsigned end = i+1<assets.rigCount() ? pop.residents[i+1].actor.firstMesh : assets.header.meshes;
            for (unsigned j=a.firstMesh; j<end; ++j) avatar[j].resident = int(i);
        }
        if (travelling[i]) {
            // Party members sweep their own controller. Keep a disabled
            // body ready for this same actor if it leaves the party.
            const auto cap = port::physics::creatureCapsule(a.height,a.radius,false);
            visitors[i].body = world->addResident(world->feet(),cap,false);
            continue;
        }
        if (assets.arrivalRig(rig) || (rig>=actorLimit && !(actorLimit && assets.encounterRig(rig))) ||
            (placements && !bound[i])) continue;
        const bool prone = bound[i] && startsProne(*placements,*bound[i]);
        if (bound[i]) initial[count++] = {i,bool(bound[i]->active)};
        auto &v = visitors[i];
        const auto capsule = port::physics::creatureCapsule(a.height,a.radius,false);
        const auto seed = vec(a.spawn);
        const bool stationary = !prone && bound[i] && bound[i]->active;
        std::optional<Vec3> feet;
        if (prone) {
            // A prone pose needs ground but no standing headroom or
            // vertical blocking capsule at the center of the body.
            if (const auto hit = world->terrain(seed)) feet = hit->point;
        } else if (stationary) {
            feet = world->placeResident(seed,capsule,assets.placeables.navigation);
        } else feet = world->standAt(seed,capsule);
        if (!feet || (!stationary && length(sub(seed,*feet)) > port::physics::stepOffset) ||
            (!placements && length(sub(world->feet(),*feet)) <= capsule.radius+assets.header.radius)) continue;
        support(v,*feet,a.radius);
        v.yaw = a.yaw;
        v.model = prone ? onSlope(*feet,a.yaw,v.ground) : place(*feet,a.yaw);
        v.prone = prone;
        v.simulated = prone && simulatesDeath(*placements,*bound[i]);
        // Plain viewer packs retain their existing sequential placement.
        // For campaign actors check static support first, then activate
        // the complete set together before placing the mobile companion.
        v.active = !placements && (i==rig || assets.placeables.actors[i-assets.rigCount()].active);
        // Reserve the controller while dormant, with collision disabled.
        // A later revival cannot partially allocate a group of actors.
        if (!v.prone || v.simulated) v.body = world->addResident(*feet,capsule,v.active && !v.prone);
    }
    if (count) {
        ResidentPlan target{};
        if (!planResidents(initial.data(),count,target,nullptr,false))
            throw std::runtime_error("UNSUPPORTED RESIDENT PLACEMENT");
        applyResidents(target,false);
    }
}

void Scene::support(Visitor &v, Vec3 feet, float radius)
{
    const auto floor = world->terrain(feet);
    v.ground = contact(feet,floor,radius);
    v.roomMask = 0;
    if (floor) for (unsigned j=0; j<assets.rooms.size(); ++j)
        if (floor->roomId==assets.rooms[j].id) v.roomMask = 1u << j;
}

void Scene::Visitor::beginChange()
{
    if (pending) return;
    previousFeet = vec(model.data()+12);
    previousYaw = yaw;
    previousGround = ground;
    previousRooms = roomMask;
    pending = true;
}

bool Scene::faceParty(unsigned slot, Vec3 target)
{
    if (!slot || slot>=partySize() || poseHeld(MotionActor::party(slot))) return false;
    const auto angle = bearing(partyFeet(slot),target);
    if (!angle) return false;
    partyTurn[slot] = angle;
    return true;
}

std::optional<Vec3> Scene::residentFeet(unsigned index) const
{
    if (index>=visitors.size() || !visitors[index].active) return {};
    return vec(visitors[index].model.data()+12);
}

std::optional<float> Scene::residentYaw(unsigned index) const
{
    if (index>=visitors.size() || !visitors[index].active) return {};
    return visitors[index].yaw;
}

unsigned Scene::partyResident(unsigned slot) const
{
    const auto first = partySize()-unsigned(recruits.size());
    return slot<first || slot>=partySize() ? ~0u : recruits[slot-first];
}

const PartyMember &Scene::followerRecord(unsigned slot) const
{
    const auto index = partyResident(slot);
    return index==~0u ? assets.follower(slot) : assets.population.residents[index].actor;
}

bool Scene::promoteResident(unsigned index)
{
    auto ids = recruits;
    ids.push_back(index);
    return setRecruits(ids);
}

bool Scene::demoteResident(unsigned index)
{
    auto ids = recruits;
    const auto found = std::find(ids.begin(),ids.end(),index);
    if (found==ids.end()) return false;
    ids.erase(found);
    return setRecruits(ids);
}

bool Scene::setRecruits(const std::vector<unsigned> &indices)
{
    if (indices==recruits) return true;
    const unsigned first = partySize()-unsigned(recruits.size());
    if (!actorLimit || indices.size()>PartyRoster::capacity-first) return false;
    std::array<unsigned,ScenePopulation::capacity> slot{};
    for (unsigned i=0; i<indices.size(); ++i) {
        const auto index = indices[i];
        if (index>=visitors.size() || slot[index]) return false;
        const auto &v = visitors[index];
        if (!v.active || v.prone || !v.supported()) return false;
        slot[index] = first+i;
    }

    // Preflight the final set of capsule sizes. An ordinary NPC is
    // narrower than a party member. A replacement can therefore be
    // obstructed even when both current positions are valid.
    struct Occupant { Vec3 feet; port::physics::Capsule cap; bool changed; };
    std::array<Occupant,2*PartyRoster::capacity> positions{};
    unsigned count = 0;
    const auto place = [&](Vec3 feet, port::physics::Capsule cap, bool changed) {
        for (unsigned i=0; i<count; ++i) {
            const auto &p = positions[i];
            if ((changed || p.changed) && capsulesOverlap(p.feet,p.cap,feet,cap)) return false;
        }
        positions[count++] = {feet,cap,changed};
        return true;
    };
    const auto capsule = [](const auto &a,bool party) {
        return port::physics::creatureCapsule(a.height,a.radius,party);
    };
    if (!controllerReleased(MotionActor::hero())) place(world->feet(),capsule(assets.header,true),false);
    for (unsigned i=1; i<first; ++i)
        if (!controllerReleased(MotionActor::party(i))) place(partyFeet(i),capsule(followerRecord(i),true),false);
    for (auto index : recruits) {
        if (slot[index] || controllerReleased(MotionActor::resident(index))) continue;
        const auto &v = visitors[index];
        const auto feet = partyFeet(v.partySlot);
        const auto cap = capsule(assets.population.residents[index].actor,false);
        const auto ground = world->standAt(feet,cap,v.body);
        if (!ground || length(sub(feet,*ground))>port::physics::stepOffset ||
            !place(feet,cap,true)) return false;
    }

    // The prospective controllers are built against the same unchanged
    // world. Each actor ignores only its own registered resident capsule.
    auto ids = indices;
    std::vector<Follower> next(first-1+ids.size());
    std::copy_n(followers.begin(),first-1,next.begin());
    auto turns = partyTurn;
    auto moved = partyMoved;
    auto ground = followerGround;
    auto prior = previous.followers;
    for (auto index : ids) {
        const auto &v = visitors[index];
        const unsigned dest = slot[index];
        const auto feet = *residentFeet(index);
        auto record = assets.population.residents[index].actor;
        const bool released = controllerReleased(MotionActor::resident(index));
        if (released && !v.partySlot) return false;
        if (!released && !place(feet,capsule(record,true),!v.partySlot)) return false;
        if (const unsigned old = v.partySlot) {
            next[dest-1] = followers[old-1];
            turns[dest] = partyTurn[old];
            moved[dest] = partyMoved[old];
            ground[dest-1] = followerGround[old-1];
            prior[dest-1] = previous.followers[old-1];
            continue;
        }
        record.spawn[0] = feet.x;
        record.spawn[1] = feet.y;
        record.spawn[2] = feet.z;
        record.yaw = v.yaw;
        try {
            next[dest-1].reset(*world,record,assets.header.radius,facing,false,
                               {next.data(),dest-1},true,v.body);
        } catch (const std::runtime_error &) { return false; }
        turns[dest].reset();
        moved[dest] = false;
        ground[dest-1] = v.ground;
        prior[dest-1] = {feet,v.yaw,v.ground};
    }
    for (auto index : ids) {
        const auto action = motionSlot(MotionActor::resident(index));
        if (action<playback.size() && playback[action].walk!=~0u) prepareMotion(action);
    }

    // The scene owns these bodies for its entire lifetime. All checks
    // and allocations are complete before changing any collision filter.
    for (auto index : ids)
        if (!visitors[index].partySlot) world->setPlacementActive(visitors[index].body,false);
    for (auto index : recruits) {
        if (slot[index]) continue;
        auto &v = visitors[index];
        const auto &record = assets.population.residents[index].actor;
        world->positionResident(v.body,partyFeet(v.partySlot),capsule(record,false));
        world->setPlacementActive(v.body,!controllerReleased(MotionActor::resident(index)));
        v.partySlot = 0;
        v.moved = false;
    }
    for (auto index : ids) visitors[index].partySlot = slot[index];
    followers.swap(next);
    recruits.swap(ids);
    partyTurn = turns;
    partyMoved = moved;
    followerGround = ground;
    previous.followers = prior;
    if (focus>=partySize()) focusParty(0);
    return true;
}

void Scene::followResident(unsigned slot, bool moved, bool run)
{
    const auto index = partyResident(slot);
    auto &v = visitors[index];
    const auto feet = partyFeet(slot);
    const auto yaw = partyYaw(slot);
    const bool changed = moved || yaw!=v.yaw || length(sub(feet,vec(v.model.data()+12)))>0;
    if (changed) {
        v.beginChange();
        v.yaw = yaw;
        v.model = place(feet,yaw);
        support(v,feet,followerRecord(slot).radius);
        followerGround[slot-1] = v.ground;
    }
    v.changed = std::exchange(v.pending,false);
    if (moved && (!v.moved || v.running!=run)) v.movementStart = ticks-1;
    v.moved = moved;
    v.running = moved && run;
    v.pendingMove = false;
}



bool Scene::setResidentYaw(unsigned index, float radians)
{
    const auto feet = residentFeet(index);
    if (!feet || !std::isfinite(radians)) return false;
    auto &v = visitors[index];
    if (v.yaw==radians) return true;
    if (v.partySlot) followers[v.partySlot-1].face(radians);
    v.beginChange();
    v.yaw = radians;
    // The upright collision capsule is invariant under a yaw rotation.
    // Shared meshes retain separate placement transforms.
    v.model = v.prone ? onSlope(*feet,radians,v.ground) : place(*feet,radians);
    return true;
}

bool Scene::faceResident(unsigned index, Vec3 target)
{
    const auto feet = residentFeet(index);
    if (!feet || poseHeld(MotionActor::resident(index))) return false;
    const auto angle = bearing(*feet,target);
    return angle && setResidentYaw(index,*angle);
}

bool Scene::crossesParty(Vec3 start, Vec3 end, port::physics::Capsule cap, unsigned self) const
{
    // Party controllers have no registered bodies. The squared distance
    // to their vertical segments has up to three quadratic pieces. Check
    // the closest XY point and the two endpoint projections, including
    // height changes. A long preview cannot jump through a party member.
    const auto d = sub(end,start);
    const float xy = d.x*d.x+d.y*d.y, full = xy+d.z*d.z;
    for (unsigned slot=0; slot<partySize(); ++slot) {
        if (slot==self || controllerReleased(MotionActor::party(slot))) continue;
        const auto p = partyFeet(slot);
        const auto body = [](const auto &a) {
            return port::physics::creatureCapsule(a.height,a.radius,true);
        };
        const auto other = slot ? body(followerRecord(slot)) : body(assets.header);
        const auto hit = [&](float t) {
            return capsulesOverlap(add(start,mul(d,unit(t))),cap,p,other);
        };
        const float projection = (p.x-start.x)*d.x+(p.y-start.y)*d.y;
        // The player can walk through an ally that was waiting. Permit
        // that ally to separate, while still rejecting a step across it.
        if (self!=~0u && slot==0 && xy>0 && projection<=0 && hit(0)) continue;
        if (hit(xy>0 ? projection/xy : 0.f)) return true;
        if (!d.z) continue;
        const float z = p.z+other.centerAboveFeet-start.z-cap.centerAboveFeet;
        const float half = .5f*(other.height+cap.height);
        if (hit((projection+(z-half)*d.z)/full) || hit((projection+(z+half)*d.z)/full))
            return true;
    }
    return false;
}

PlayerStep Scene::stepPartyFrom(unsigned slot, Vec3 feet, float dx, float dy) const
{
    if (!slot || slot>=partySize() || poseHeld(MotionActor::party(slot)) ||
        controllerReleased(MotionActor::party(slot))) return {feet};
    const auto &record = followerRecord(slot);
    const auto cap = port::physics::creatureCapsule(record.height,record.radius,true);
    auto step = world->stepFrom(feet,cap,dx,dy);
    if (step.accepted && crossesParty(feet,step.feet,cap,slot)) {
        step.feet = feet;
        step.accepted = false;
        step.side = true;
    }
    return step;
}

PlayerStep Scene::movePartyMember(unsigned slot, float dx, float dy, bool run)
{
    if (!slot || slot>=partySize()) return {};
    const auto origin = partyFeet(slot);
    if (poseHeld(MotionActor::party(slot)) || controllerReleased(MotionActor::party(slot)) ||
        !std::isfinite(dx*dx+dy*dy)) return {origin};
    paths[motionSlot(MotionActor::party(slot))].reset();
    return applyPartyStep(slot,stepPartyFrom(slot,origin,dx,dy),run);
}

PlayerStep Scene::applyPartyStep(unsigned slot, PlayerStep step, bool run)
{
    auto &ally = followers[slot-1];
    const auto origin = ally.feet();
    ally.applyStep(step,run);
    // The script may read the resident and the party view of this same
    // actor before tick(). Preserve the previous endpoint for rendering.
    const unsigned index = partyResident(slot);
    if (index!=~0u && step.accepted && length(sub(step.feet,origin))>0) {
        auto &v = visitors[index];
        v.beginChange();
        v.yaw = ally.yaw();
        v.model = place(step.feet,v.yaw);
        support(v,step.feet,followerRecord(slot).radius);
    }
    return step;
}

bool Scene::canStandResident(unsigned index, Vec3 target) const
{
    if (index>=visitors.size()) return false;
    const auto &v = visitors[index];
    if (!v.active || v.prone || v.partySlot || controllerReleased(MotionActor::resident(index))) return false;
    const auto &a = assets.population.residents[index].actor;
    const auto cap = port::physics::creatureCapsule(a.height,a.radius,false);
    const auto feet = world->standAt(target,cap,v.body);
    return feet && length(sub(*feet,target))<=port::physics::stepOffset &&
           !crossesParty(*feet,*feet,cap);
}

PlayerStep Scene::stepResidentFrom(unsigned index, Vec3 feet, float dx, float dy) const
{
    if (index>=visitors.size()) return {feet};
    const auto &v = visitors[index];
    if (!v.active || v.prone || v.partySlot || poseHeld(MotionActor::resident(index)) ||
        controllerReleased(MotionActor::resident(index))) return {feet};
    const auto &a = assets.population.residents[index].actor;
    const auto cap = port::physics::creatureCapsule(a.height,a.radius,false);
    auto step = world->stepFrom(feet,cap,dx,dy,v.body);
    if (step.accepted && crossesParty(feet,step.feet,cap)) {
        step.feet = feet;
        step.accepted = false;
        step.side = true;
    }
    return step;
}

PlayerStep Scene::moveResident(unsigned index, float dx, float dy, bool run)
{
    const auto feet = residentFeet(index);
    if (!feet) return {};
    paths[motionSlot(MotionActor::resident(index))].reset();
    return applyResidentStep(index,*feet,stepResidentFrom(index,*feet,dx,dy),run);
}

PlayerStep Scene::applyResidentStep(unsigned index, Vec3 origin, PlayerStep step, bool run)
{
    if (!step.accepted) return step;
    const auto delta = sub(step.feet,origin);
    if (!delta.x && !delta.y && !delta.z) return step;
    auto &v = visitors[index];
    const auto &a = assets.population.residents[index].actor;
    const auto cap = port::physics::creatureCapsule(a.height,a.radius,false);
    v.beginChange();
    world->positionResident(v.body,step.feet,cap);
    if (std::hypot(delta.x,delta.y)>.001f) {
        v.pendingMove = true;
        v.pendingRun = run;
        const auto slot = motionSlot(MotionActor::resident(index));
        if (slot<playback.size() && playback[slot].walk!=~0u) prepareMotion(slot);
        v.yaw = std::atan2(delta.x,delta.y);
    }
    v.model = place(step.feet,v.yaw);
    support(v,step.feet,a.radius);
    return step;
}

PlayerStep Scene::moveToward(MotionActor actor, Vec3 goal, float distance, bool run)
{
    const auto slot = motionSlot(actor);
    if (slot>=paths.size() || actor.role==MotionActor::Role::hero) return {};
    const bool follower = actor.role==MotionActor::Role::companion;
    const auto i = follower ? actor.index+1 : actor.index;
    const auto feet = follower ? std::optional<Vec3>(partyFeet(i)) : residentFeet(i);
    if (!feet) return {};
    if (poseHeld(actor) || controllerReleased(actor) || (!follower && (visitors[i].prone || visitors[i].partySlot)) ||
        !std::isfinite(distance) || distance<0 || !std::isfinite(length(sub(goal,*feet))))
        return {*feet};
    if (!distance) {
        paths[slot].reset();
        return follower ? movePartyMember(i,0,0,run) : moveResident(i,0,0,run);
    }
    const auto &record = follower ? followerRecord(i) : assets.population.residents[i].actor;
    const auto cap = port::physics::creatureCapsule(record.height,record.radius,follower);
    const auto sweep = [&](Vec3 start, float dx, float dy) {
        return follower ? stepPartyFrom(i,start,dx,dy) : stepResidentFrom(i,start,dx,dy);
    };
    const auto &grid = assets.placeables.navigation;
    const auto clear = [&](Vec3 p) {
        if (grid.empty()) return true;
        const auto z = grid.clearHeight(p.x,p.y,.5f*cap.radius);
        return z && std::abs(p.z-*z)<=port::physics::stepOffset;
    };
    const auto step = paths[slot].next(*feet,goal,distance,cap.radius,ticks,sweep,clear);
    return follower ? applyPartyStep(i,step,run) : applyResidentStep(i,*feet,step,run);
}

bool Scene::isResidentProne(unsigned index) const
{
    return index<visitors.size() && visitors[index].prone;
}

bool Scene::needsController(unsigned index, const PositionPlan *positions) const
{
    if (controllerReleased(MotionActor::resident(index))) return false;
    return !visitors[index].prone || (positions && (*positions)[index] && (*positions)[index]->wake);
}

bool Scene::clearOfActors(unsigned index, Vec3 feet, const ResidentPlan &active,
                          const PositionPlan *positions, bool checkFollower) const
{
    const auto capsule = [](const auto &actor, bool party) {
        return port::physics::creatureCapsule(actor.height,actor.radius,party);
    };
    const auto &residents = assets.population.residents;
    const auto cap = capsule(residents[index].actor,visitors[index].partySlot!=0);
    if (!controllerReleased(MotionActor::hero()) &&
        capsulesOverlap(feet,cap,world->feet(),capsule(assets.header,true))) return false;
    // Recruits have an entry in visitors, including any pending move.
    if (checkFollower) for (unsigned i=1; i<partySize(); ++i) {
        if (partyResident(i)!=~0u || controllerReleased(MotionActor::party(i))) continue;
        if (capsulesOverlap(feet,cap,partyFeet(i),capsule(followerRecord(i),true))) return false;
    }
    for (unsigned i=0; i<visitors.size(); ++i) {
        const auto &other = visitors[i];
        if (index==i || !active[i] || !needsController(i,positions) || !other.supported()) continue;
        const auto point = positions && (*positions)[i] ? (*positions)[i]->feet : vec(other.model.data()+12);
        if (capsulesOverlap(feet,cap,point,capsule(residents[i].actor,other.partySlot!=0))) return false;
    }
    return true;
}

bool Scene::planResidents(const ResidentChange *changes, std::size_t count, ResidentPlan &target,
                          unsigned *refused, bool checkFollower, const PositionPlan *positions) const
{
    const auto reject = [&](unsigned index) {
        if (refused) *refused = index;
        return false;
    };
    for (unsigned i=0; i<visitors.size(); ++i) target[i] = visitors[i].active;
    for (std::size_t i=0; i<count; ++i) {
        const auto [index,active] = changes[i];
        if (index>=visitors.size()) return reject(index);
        target[index] = active;
    }
    // Check changes against the final set, so two actors may trade
    // positions without making either one temporarily non-colliding.
    for (unsigned i=0; i<visitors.size(); ++i) {
        const auto &v = visitors[i];
        if (v.partySlot && !target[i]) return reject(i);
        const bool moved = positions && (*positions)[i];
        if (!target[i] || (v.active && !moved) || !needsController(i,positions)) continue;
        if (!v.supported()) return reject(i);
        const auto p = moved ? (*positions)[i]->feet : vec(v.model.data()+12);
        if (!clearOfActors(i,p,target,positions,checkFollower)) return reject(i);
    }
    return true;
}

void Scene::applyPositions(const PositionPlan &positions, const ResidentPlan &target)
{
    for (unsigned i=0; i<visitors.size(); ++i) {
        if (!positions[i]) continue;
        paths[motionSlot(MotionActor::resident(i))].reset();
        auto &v = visitors[i];
        const auto &a = assets.population.residents[i].actor;
        const auto feet = positions[i]->feet;
        if (positions[i]->wake) {
            v.prone = false;
            auto &state = playback[motionSlot(MotionActor::resident(i))];
            state.track = ~0u;
            state.stood = ticks;
        }
        v.yaw = positions[i]->yaw.value_or(v.yaw);
        support(v,feet,a.radius);
        v.model = v.prone ? onSlope(feet,v.yaw,v.ground) : place(feet,v.yaw);
        // Teleports do not interpolate through intervening walls or
        // carry a controller's movement command across the jump.
        v.pending = v.pendingMove = v.changed = v.moved = false;
        if (const auto slot = v.partySlot) {
            auto &member = followers[slot-1];
            member.position = feet;
            member.face(v.yaw);
            member.command.reset();
            member.start = member.count = 0;
            member.following = false;
            partyTurn[slot].reset();
            partyMoved[slot] = false;
            followerGround[slot-1] = v.ground;
            previous.followers[slot-1] = {feet,v.yaw,v.ground};
        } else if (!v.prone) {
            world->positionResident(v.body,feet,port::physics::creatureCapsule(a.height,a.radius,false));
            if (positions[i]->wake && v.active && target[i] && needsController(i,nullptr))
                world->setPlacementActive(v.body,true);
        }
    }
}

void Scene::applyResidents(const ResidentPlan &target, bool animate)
{
    std::array<bool,ScenePopulation::capacity> refreshed{};
    for (const bool enable : {false,true}) {
        for (unsigned i=0; i<visitors.size(); ++i) {
            auto &v = visitors[i];
            if (target[i]!=enable || v.active==enable) continue;
            if (needsController(i,nullptr)) world->setPlacementActive(v.body,enable);
            v.active = enable;
            if (!enable) {
                stopMotion(MotionActor::resident(i));
                v.pending = v.pendingMove = v.changed = v.moved = false;
            }
            const auto rig = assets.rigFor(i);
            if (enable && animate && !refreshed[rig]) {
                sampleResident(rig);
                refreshed[rig] = true;
            }
        }
    }
}

bool Scene::canSetResidentsActive(const ResidentChanges &changes, unsigned *refused) const
{
    return canApplyChanges(changes,{},refused);
}

bool Scene::setResidentsActive(const ResidentChanges &changes, unsigned *refused)
{
    return applyChanges(changes,{},refused);
}

bool Scene::canSetResidentActive(unsigned index, bool active) const
{
    const ResidentChange one{index,active};
    ResidentPlan plan{};
    PlaceablePlan props;
    return planResidents(&one,1,plan,nullptr) && checkPlaceables(props,plan,nullptr,nullptr);
}

bool Scene::setResidentActive(unsigned index, bool active)
{
    const ResidentChange one{index,active};
    ResidentPlan plan{};
    PlaceablePlan props;
    if (!planResidents(&one,1,plan,nullptr) || !checkPlaceables(props,plan,nullptr,nullptr)) return false;
    applyResidents(plan,true);
    return true;
}

void Scene::sampleResident(unsigned i)
{
    auto &v = visitors[i];
    const auto &r = assets.population.residents[i];
    const auto range = assets.bonesFor(r.actor.firstMesh);
    // A deterministic phase per resident keeps shared idle clips out of
    // lockstep. Reducing sample rate never slows the animation clock.
    const double phase = std::fmod(ticks/(30.*r.seconds) + i*.61803398875,1.);
    const float length = float(assets.header.frames-1);
    const float frame = std::min(std::nextafter(length,0.f),float(phase * length));
    poseParts({frame,1},v.parts,range.first,range.first+range.count,true);
    v.sampled = ticks;
}

Scene::View Scene::currentView() const
{
    View view{world->feet(), eye, ahead, yaw, pitch, facing, leaderGround, visibleRooms, firstPerson};
    for (unsigned i=0; i<followers.size(); ++i)
        view.followers[i] = {followers[i].feet(),followers[i].yaw(),followerGround[i]};
    return view;
}

Scene::View Scene::renderView(float fraction) const
{
    auto view = currentView();
    if (fraction >= 1) return view;
    if (fraction <= 0) return previous;
    auto blend = [fraction](Vec3 a, Vec3 b) { return add(a,mul(sub(b,a),fraction)); };
    auto angle = [fraction](float a, float b) { return a + fraction*std::remainder(b-a,2*pi); };
    auto shadow = [fraction](const GroundContact &a, GroundContact &b) {
        if (a.radius && b.radius)
            for (unsigned i=0; i<3; ++i) b.center[i] += (1-fraction)*(a.center[i]-b.center[i]);
    };
    view.feet = blend(previous.feet,view.feet);
    view.facing = angle(previous.facing,view.facing);
    shadow(previous.leaderGround,view.leaderGround);
    for (unsigned i=0; i<followers.size(); ++i) {
        const auto &old = previous.followers[i];
        auto &next = view.followers[i];
        next.feet = blend(old.feet,next.feet);
        next.facing = angle(old.facing,next.facing);
        shadow(old.ground,next.ground);
    }
    view.yaw = angle(previous.yaw,view.yaw);
    view.pitch = previous.pitch + fraction*(view.pitch-previous.pitch);
    const float c = std::cos(view.pitch);
    view.ahead = {std::sin(view.yaw)*c, std::cos(view.yaw)*c, std::sin(view.pitch)};
    // Endpoints on either side of a corner do not imply a clear midpoint.
    // Probe the rendered view independently without moving the controller.
    const auto center=focus ? view.followers[focus-1].feet : view.feet;
    const auto height=focus ? followerRecord(focus).height : assets.header.height;
    const auto target = add(center, {0,0,height*.67f});
    float back = distance;
    if (!view.firstPerson && back > 0) {
        const auto hit = world->ray(target, mul(view.ahead, -back));
        if (hit) back = std::clamp(hit->distance - .16f, .04f, back);
        view.firstPerson = back < .8f;
    }
    view.eye = view.firstPerson ? add(center, {0,0,height*.93f})
                                : sub(target,mul(view.ahead,back));
    view.rooms |= previous.rooms;
    return view;
}

void Scene::prepare(Frame &frame, unsigned width, unsigned height, float fraction)
{
    const auto view = renderView(fraction);
    const auto &eye = view.eye, &ahead = view.ahead;
    const auto right = Vec3{std::cos(view.yaw),-std::sin(view.yaw),0};
    const auto vp = cameraMatrix(eye, right, ahead, float(width)/height);
    const Frustum frustum(vp);
    std::array<Matrix,PartyRoster::capacity> bodies;
    bodies[0] = place(view.feet, view.facing);
    counts.visible = counts.visited = counts.playerDraws = counts.companionDraws = counts.triangles = 0;
    counts.residentActors = counts.residents = counts.residentDraws = counts.residentUpdates = 0;
    counts.cells = unsigned(cells.size());
    frame.clear = color(assets.header.sky);
    frame.batches.clear();
    frame.ui.clear();
    frame.contacts.clip = vp;
    frame.contacts.count = 0;
    frame.batches.reserve(drawSlots);
    opaque.clear();
    alpha.clear();
    auto show = [&](unsigned j, float d2, unsigned object = world::unknown) {
        const auto idx = assets.instances[j].mesh;
        const auto flags = assets.meshes[idx].flags;
        if (flags&weaponMeshes) {
            const auto actor = avatar[idx].resident>=0 ? MotionActor::resident(object) :
                                                       MotionActor::party(object);
            if (!(flags & (weaponSet(actor) ? alternateWeapon : primaryWeapon))) return;
        }
        const bool blended = !(flags & cutout) &&
            ((flags & billboard) || (assets.instances[j].tint >> 24) != 255);
        auto &queue = blended ? alpha : opaque;
        queue.push_back({j,idx,d2,object});
    };
    for (const auto &cell : cells) {
        if (frustum.outside(cell.center, cell.radius)) continue;
        ++counts.visited;
        for (auto j : cell.objects) {
            const auto &obj = assets.instances[j];
            if (obj.roomMask && !(view.rooms & obj.roomMask)) continue;
            const auto p = vec(obj.center), delta = sub(p,eye);
            const float d2 = dot(delta,delta);
            if (d2 < obj.nearDistance*obj.nearDistance || d2 >= obj.farDistance*obj.farDistance ||
                frustum.outside(p, obj.radius)) continue;
            show(j,d2);
        }
    }
    for (unsigned i=0; i<placed.size(); ++i) {
        if (!placed[i].current.active) continue;
        const auto &o = assets.placeables.objects[i];
        const auto delta = sub(vec(o.feet),eye);
        const float d2 = dot(delta,delta);
        if (frustum.outside(vec(o.feet),o.radius)) continue;
        const auto &model = assets.placeables.models[o.model];
        for (unsigned j=0; j<model.parts; ++j) show(o.firstInstance+j,d2,i);
    }
    static_assert(PartyRoster::capacity < GroundContacts::capacity);
    PartyMask visible{};
    visible[0] = (focus || !view.firstPerson) && !partyParts[0].empty();
    if (visible[0]) {
        if (view.leaderGround.radius) frame.contacts.discs[frame.contacts.count++] = view.leaderGround;
        for (auto j : partyParts[0]) show(j,distance*distance,0);
    }
    for (unsigned i=1; i<partySize(); ++i) {
        if (partyParts[i].empty()) continue; // A recruit is drawn once by its original rig.
        if (i==focus && view.firstPerson) continue;
        const auto &ally = view.followers[i-1];
        const auto &member = assets.follower(i);
        const auto height = member.height;
        const auto center = add(ally.feet,{0,0,height*.5f});
        const auto relative = sub(center,eye);
        const auto d2 = dot(relative,relative);
        // Prevent the camera entering an ally's head. Use a sphere that
        // covers the weapon and the full animation envelope for culling.
        const float depth = dot(relative,ahead);
        const auto subject=focus ? view.followers[focus-1].feet : view.feet;
        const float leaderDepth = dot(sub(subject,eye),ahead);
        const bool obstructs = i!=focus && !view.firstPerson && depth > 0 && depth < leaderDepth-.3f &&
                               std::abs(dot(relative,right)) < member.radius &&
                               std::abs(ally.feet.z-subject.z) < height;
        if (!obstructs && d2 > .25f && !frustum.outside(center,height*1.35f)) {
            visible[i] = true;
            bodies[i] = place(ally.feet,ally.facing);
            if (ally.ground.radius) frame.contacts.discs[frame.contacts.count++] = ally.ground;
            for (auto j : partyParts[i]) show(j,d2,i);
        }
    }
#ifdef DAO_AREA_INTERPOLATED_POSES
    // The playheads keep advancing when hidden. On re-entry sample the
    // current phase directly, with no catch-up poses or stale streams.
    renderPartyPose(fraction,visible);
#endif
    // Only the visual pose of active ambient residents is decimated.
    // Collision and interaction state change only through gameplay.
    // Refresh the most overdue visible pose first to spread skinning work.
    float priority = 0;
    unsigned refresh = 0;
    std::array<bool,ScenePopulation::capacity> drawn{};
    const auto partyContacts = frame.contacts.count;
    std::array<float,GroundContacts::capacity> depth{};
    const auto interpolate = [&](const Visitor &v) { return v.changed && !v.pending && fraction<1; };
    for (unsigned i = 0; i < visitors.size(); ++i) {
        auto &v = visitors[i];
        if (!v.active) continue;
        if (view.firstPerson && focus && v.partySlot==focus) continue;
        const bool blend = interpolate(v);
        if (v.roomMask && !(view.rooms & v.roomMask) &&
            (!blend || (v.previousRooms && !(view.rooms & v.previousRooms)))) continue;
        auto feet = vec(v.model.data()+12);
        auto ground = v.ground;
        if (blend) {
            const float t = unit(fraction);
            feet = add(v.previousFeet,mul(sub(feet,v.previousFeet),t));
            const float turn = v.previousYaw+t*std::remainder(v.yaw-v.previousYaw,2*pi);
            if (v.previousGround.radius && ground.radius)
                for (unsigned j=0; j<3; ++j)
                    ground.center[j] += (1-t)*(v.previousGround.center[j]-ground.center[j]);
            v.display = v.prone ? onSlope(feet,turn,ground) : place(feet,turn);
        }
        const auto height = assets.population.residents[i].actor.height;
        const auto center = add(feet,{0,0,v.prone ? 0.f : height*.5f});
        const auto delta = sub(center,eye);
        const float d2 = dot(delta,delta);
        if (d2 < .25f || frustum.outside(center,height)) continue;
        const auto rig = assets.rigFor(i);
        const auto &source = visitors[rig];
        ++counts.residentActors;
        if (!drawn[rig]) {
            ++counts.residents;
            drawn[rig] = true;
        }
        if (ground.radius) {
            // Retain party contacts and spend the remaining GXM budget on
            // the nearest visible feet. Distant actors still draw normally.
            auto &contacts = frame.contacts;
            unsigned slot = contacts.count;
            if (slot<depth.size()) ++contacts.count;
            else {
                slot = unsigned(std::max_element(depth.begin()+partyContacts,depth.end())-depth.begin());
                if (depth[slot]<=d2) slot = GroundContacts::capacity;
            }
            if (slot<depth.size()) {
                contacts.discs[slot] = ground;
                depth[slot] = d2;
            }
        }
        for (auto j : source.parts) show(j,d2,i);
        if (v.prone) continue;
        const unsigned period = d2 < 16.f ? 4u : d2 < 100.f ? 8u : 15u;
        const float due = float(ticks-source.sampled)/period;
        if (due >= 1 && due > priority) {
            priority = due;
            refresh = rig;
        }
    }
    // HUD redraws and captures can prepare the same simulation tick
    // several times. Keep the visual budget independent of those calls.
    if (priority && lastIdleUpdate != ticks) {
        sampleResident(refresh);
        lastIdleUpdate = ticks;
        ++counts.residentUpdates;
    }
    // Adjacent opaque batches reuse geometry state and texture bindings.
    // GXM cutout materials write depth. Only blended materials need distance order.
    std::sort(opaque.begin(), opaque.end(), [&](Visible a, Visible b) {
        const auto u = assets.meshes[a.mesh].texture, v = assets.meshes[b.mesh].texture;
        if (u != v) return u < v;
        return a.mesh != b.mesh ? a.mesh < b.mesh : a.distance2 < b.distance2;
    });
    std::sort(alpha.begin(), alpha.end(), [](Visible a, Visible b) { return a.distance2 > b.distance2; });
    for (const auto *queue : {&opaque, &alpha}) {
        for (const auto &v : *queue) {
            const auto &obj = assets.instances[v.index];
            const auto &m = assets.meshes[v.mesh];
            Matrix model;
            if (m.flags & placeable) model = placeableModel(v.object,v.index,fraction);
            else std::copy_n(obj.model, 16, model.begin());
            if (m.flags & billboard) {
                const float scale = length(vec(model.data()));
                model[0] = right.x*scale; model[1] = right.y*scale; model[2] = 0;
                model[4] = -right.y*scale; model[5] = right.x*scale; model[6] = 0;
            }
            if (m.flags & player) {
                const int npc = avatar[v.mesh].resident;
                if (npc >= 0) {
                    const auto &resident = visitors[v.object];
                    model = multiply(interpolate(resident) ? resident.display : resident.model,model);
                    if (resident.partySlot) ++counts.companionDraws;
                    else ++counts.residentDraws;
                } else {
                    model = multiply(bodies[v.object],model);
                    if (v.object) ++counts.companionDraws;
                    else ++counts.playerDraws;
                }
            }
            auto &draw = frame.batches.emplace_back();
            draw.mesh = v.mesh;
            draw.model = model;
            draw.clip = multiply(vp, model);
            draw.tint = obj.tint;
            draw.animated = m.firstSkin == noSkin ? nullptr : avatar[v.mesh].result.data();
            draw.poseRevision = avatar[v.mesh].revision;
            if (draw.animated && !playback.empty()) {
                const auto actor = avatar[v.mesh].resident>=0 ? MotionActor::resident(v.object) :
                                   MotionActor::party(v.object);
                const auto slot = motionSlot(actor);
                if (const auto *vertices = motionVertices(slot,v.mesh,fraction)) {
                    draw.animated = vertices;
                    // Different placements of one mesh can play unrelated
                    // motions in this frame. Never alias their GXM cache.
                    draw.poseRevision = 0;
                }
            }
            // The GXM static light cache assumes a fixed normal transform.
            // A rotating or translated part uses its live pose instead.
            draw.instance = (m.flags&placeable) ? world::unknown : v.index;
            draw.projectedPixels = float(height)*obj.radius / std::sqrt(std::max(.01f,v.distance2));
            counts.triangles += m.indexCount / 3;
        }
    }
    counts.visible = unsigned(frame.batches.size());
    counts.culled = drawSlots-counts.visible;
}
} // namespace dao::vita
