#include "bodies_internal.h"
#ifdef DAO_BOX3D_STEP_TRACE
#include "step_trace.h"
#endif
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace dao::collision {
using namespace detail;
namespace settings = port::physics;
namespace {
bool ownsTrigger(const ShapeRecord &sensor, const ShapeRecord &visitor)
{
    if (!(visitor.info.flags & triggerFlags)) return true;
    // The 2.8.3 reference sent exactly one direction in 324 primitive
    // crossings. Spheres precede boxes, then capsules. Equal kinds use
    // creation order, which also held in probes with recycled body slots.
    // Use creation order alone for unmeasured mesh and convex pairs.
    const auto primitive = [](Kind k) {
        return k == Kind::sphere || k == Kind::box || k == Kind::capsule;
    };
    const auto a = sensor.info.kind, b = visitor.info.kind;
    if (a != b && primitive(a) && primitive(b)) return a < b;
    return sensor.creationOrder < visitor.creationOrder;
}

bool chooseContact(b3ShapeId a, b3ShapeId b, b3Pos point, b3Vec3 normal, void *)
{
    const auto velocityA = b3Body_GetWorldPointVelocity(b3Shape_GetBody(a), point);
    const auto velocityB = b3Body_GetWorldPointVelocity(b3Shape_GetBody(b), point);
    const float closing = b3Dot(b3Sub(velocityA, velocityB), normal);
    const bool outer = (b3Shape_GetFilter(a).categoryBits & UINT32_MAX) != 0;
    if (outer != (closing > bounceSpeed)) return false;
    if (outer && b3Shape_GetType(a) != b3_meshShape && b3Shape_GetType(b) != b3_meshShape) {
        // Disable speculative impacts while there is still positive clearance.
        const auto pa = b3Shape_GetClosestPoint(a, point);
        const auto pb = b3Shape_GetClosestPoint(b, point);
        if (b3Dot(b3Sub(pb, pa), normal) > 1e-5f) return false;
    }
    return true;
}

// The original solver applies gravity before restitution and advances
// with the rebounding velocity. Only correct isolated linear impacts.
// Compound strikes, jointed bodies and moving pairs stay with Box3D.
void reconcile(const BodyRecord &old, float seconds)
{
    const auto body = old.body;
    if (old.impacts != Impacts::isolated || b3Body_GetJointCount(body)) return;
    const auto n = old.normal;
    const float incoming = b3Dot(old.velocity, n) + seconds * old.options.gravityScale * settings::gravity * n.z;
    const auto velocity = b3Body_GetLinearVelocity(body);
    if (incoming >= -bounceSpeed || b3Dot(velocity, n) <= 0) return;
    // Reject impacts that put a significant share of the incoming
    // normal energy into spin. This keeps the check independent of
    // mass, body size and drop speed.
    const auto spin = b3InvRotateVector(b3Body_GetRotation(body), b3Body_GetAngularVelocity(body));
    const auto inertia = b3Body_GetLocalRotationalInertia(body);
    if (b3Dot(spin, b3MulMV(inertia, spin)) > .001f * b3Body_GetMass(body) * incoming * incoming)
        return;
    b3ContactData contacts[2]{};
    if (b3Body_GetContactData(body, contacts, 2) != 1 || contacts[0].manifoldCount != 1)
        return;
    const auto a = b3Shape_GetSurfaceMaterial(contacts[0].shapeIdA);
    const auto b = b3Shape_GetSurfaceMaterial(contacts[0].shapeIdB);
    const float rebound = -mixRestitution(a.restitution, a.userMaterialId, b.restitution, b.userMaterialId) * incoming;
    const auto position = b3Body_GetPosition(body);
    const float traveled = b3Dot(b3Sub(position, old.start.p), n);
    const float correction = seconds * rebound - traveled;
    const b3Manifold &patch = *contacts[0].manifolds;
    const bool isA = B3_ID_EQUALS(body, b3Shape_GetBody(contacts[0].shapeIdA));
    b3Vec3 centroid{};
    for (int j = 0; j < patch.pointCount; ++j) {
        const auto &p = patch.points[j];
        centroid = b3Add(centroid, isA ? p.anchorA : p.anchorB);
    }
    if (patch.pointCount > 0) centroid = b3MulSV(1.f / patch.pointCount, centroid);
    const bool central = b3LengthSquared(b3Cross(centroid, n)) < 1.e-8f &&
                         b3LengthSquared(b3Cross(old.velocity, n)) < 1.e-8f &&
                         b3LengthSquared(old.spin) < 1.e-8f;
    if (central) {
        // A centered, normal impulse produces no torque.
        b3Body_SetAngularVelocity(body, b3Vec3_zero);
        b3Body_SetLinearVelocity(body, b3MulSV(rebound, n));
        b3Body_SetTransform(body, b3MulAdd(old.start.p, seconds * rebound, n), old.start.q);
        return;
    }
    b3Body_SetLinearVelocity(body, b3MulAdd(velocity, rebound - b3Dot(velocity, n), n));
    b3Body_SetTransform(body, b3MulAdd(position, correction, n), b3Body_GetRotation(body));
}
} // namespace

World::Impl::Impl()
{
    auto def = b3DefaultWorldDef();
    def.gravity = {0, 0, settings::gravity};
    // The SDK reports -2 for the approach speed. Box3D takes a magnitude.
    def.restitutionThreshold = bounceSpeed;
    def.frictionCallback = mixFriction;
    def.restitutionCallback = mixRestitution;
    def.enableContinuous = false;
    def.hitEventThreshold = bounceSpeed;
    world = b3CreateWorld(&def);
    if (B3_IS_NULL(world)) throw std::runtime_error("Box3D world creation failed");
    for (unsigned i = 0; i < groups.size(); ++i) groups[i] = settings::contacts(i);
    b3World_SetCustomFilterCallback(world, filter, this);
    b3World_SetPreSolveCallback(world, chooseContact, nullptr);
}

World::Impl::~Impl()
{
    // Mesh shapes retain pointers into meshes until the world is destroyed.
    b3DestroyWorld(world);
}

World::World(const Area &area) : impl(std::make_unique<Impl>()) { addArea(area); }
World::~World() = default;

const std::vector<CollisionEvent> &World::events() const { return impl->events; }

void World::Impl::collectEvents(bool haveDynamics)
{
    // Compare snapshots by logical shape ID. Box3D can switch from the
    // exterior to an inset shape during a single continuous contact.
    // Snapshots also keep end events safe after their bodies are deleted.
    Contacts current;
    auto add = [&](const ShapeInfo &a, const ShapeInfo &b, bool trigger) -> CollisionEvent & {
        const PairKey key{trigger, a.body, a.shape, b.body, b.shape};
        // Multiple solver contacts can contribute to one logical event.
        if (auto found = current.find(key); found != current.end()) return found->second;
        // Reuse the map node, but replace the entire previous snapshot.
        // At the end of the step only departing pairs remain in touching.
        if (auto node = touching.extract(key)) {
            node.mapped() = CollisionEvent{trigger ? EventType::triggerStay : EventType::contactStay, a, b};
            return current.insert(std::move(node)).position->second;
        }
        const auto type = trigger ? EventType::triggerEnter : EventType::contactBegin;
        return current.try_emplace(key, CollisionEvent{type, a, b}).first->second;
    };

    // Box3D only creates solver contacts for pairs with at least one
    // dynamic body. Sensors, no-response overlaps and end events still
    // need updating on steps driven entirely by animation.
    if (haveDynamics) {
        for (const auto *record : moving) {
            const auto body = record->body;
            const int capacity = b3Body_GetContactCapacity(body);
            if (std::size_t(capacity) > contactBuffer.size()) contactBuffer.resize(capacity);
            const int count = b3Body_GetContactData(body, contactBuffer.data(), capacity);
            for (int i = 0; i < count; ++i) {
                const auto &c = contactBuffer[i];
                const auto &a = QueryAccess::metadata(c.shapeIdA);
                const auto &b = QueryAccess::metadata(c.shapeIdB);
                // Each dynamic pair appears on both bodies' contact lists.
                const bool isA = B3_ID_EQUALS(body, b3Shape_GetBody(c.shapeIdA));
                if (a.type != BodyType::fixed && b.type != BodyType::fixed && !isA) continue;
                const bool flip = a.body > b.body;
                auto &event = flip ? add(b, a, false) : add(a, b, false);
                float strongest = -1;
                for (int j = 0; j < c.manifoldCount; ++j) {
                    const auto &patch = c.manifolds[j];
                    for (int k = 0; k < patch.pointCount; ++k) {
                        const auto &point = patch.points[k];
                        if (point.totalNormalImpulse > strongest) {
                            strongest = point.totalNormalImpulse;
                            event.point = toGame(b3Add(record->center, isA ? point.anchorA : point.anchorB));
                            event.normal = toGame(flip ? b3Neg(patch.normal) : patch.normal);
                        }
                        if (b3Body_IsAwake(body)) event.impulse += point.totalNormalImpulse;
                    }
                }
            }
        }
    }

    auto motion = [&](BodyId id, TriggerMotion &out) {
        // A removed visitor has only its last overlap snapshot.
        if (const auto *record = bodies.find(id)) {
            out.position = toGame(b3Body_GetPosition(record->body));
            out.velocity = toGame(b3Body_GetLinearVelocity(record->body));
        }
    };
    for (const auto *sensor : sensors) {
        const auto shape = sensor->exterior;
        const int capacity = b3Shape_GetSensorCapacity(shape);
        if (std::size_t(capacity) > visitorBuffer.size()) visitorBuffer.resize(capacity);
        const int count = b3Shape_GetSensorData(shape, visitorBuffer.data(), capacity);
        for (int i = 0; i < count; ++i) {
            const auto &a = sensor->info;
            const auto &visitor = *static_cast<const ShapeRecord *>(b3Shape_GetUserData(visitorBuffer[i]));
            const auto &b = visitor.info;
            if (a.flags & triggerFlags) {
                if (!ownsTrigger(*sensor, visitor)) continue;
                auto &event = add(a, b, true);
                motion(a.body, event.motionA);
                motion(b.body, event.motionB);
            } else if (!(b.flags & triggerFlags)) {
                // An actor with response disabled still reports ordinary
                // overlaps, with no contact impulse.
                if (a.body < b.body) add(a, b, false);
                else add(b, a, false);
            }
        }
    }
    for (auto &[key, event] : touching) {
        const bool trigger = std::get<0>(key);
        if (trigger && !(event.a.flags & triggerLeave)) continue;
        if (trigger) {
            motion(event.a.body, event.motionA);
            motion(event.b.body, event.motionB);
        }
        event.type = trigger ? EventType::triggerLeave : EventType::contactEnd;
        event.impulse = 0;
        events.push_back(event);
    }
    for (const auto &entry : current) {
        const auto &event = entry.second;
        if (event.type == EventType::triggerEnter && !(event.a.flags & triggerEnter)) continue;
        if (event.type == EventType::triggerStay && !(event.a.flags & triggerStay)) continue;
        events.push_back(event);
    }
    touching.swap(current);
}

void World::Impl::stepBodies(float seconds)
{
#ifdef DAO_BOX3D_STEP_TRACE
    diagnostic::StepTrace trace;
#endif
    bool haveDynamics = false;
    for (auto *record : moving) {
        const auto body = record->body;
        if (record->target) b3Body_SetTargetTransform(body, *record->target, seconds, true);
        if (record->options.type != BodyType::dynamic) continue;
        haveDynamics = true;
        // Only a dynamic body can rebound against static scenery.
        record->start = b3Body_GetTransform(body);
        record->velocity = b3Body_GetLinearVelocity(body);
        record->spin = b3Body_GetAngularVelocity(body);
        record->impacts = Impacts::none;
    }
    if (haveDynamics) {
        // The contact anchor can be on either body, including a
        // kinematic partner. Capture the step's original world centres.
        for (auto *record : moving) record->center = b3Body_GetWorldCenter(record->body);
    }
    driveJoints(seconds);
#ifdef DAO_BOX3D_STEP_TRACE
    const auto prepare = trace.elapsed();
    const auto preparedCpu = trace.threadTime();
#endif
    b3World_Step(world, seconds, 1);
#ifdef DAO_BOX3D_STEP_TRACE
    const auto integrate = trace.elapsed();
    const auto integratedCpu = trace.threadTime();
#endif
    collectEvents(haveDynamics);
#ifdef DAO_BOX3D_STEP_TRACE
    const auto gather = trace.elapsed();
    const auto gatheredCpu = trace.threadTime();
#endif
    // Box3D publishes a contiguous list of poses changed by simulation.
    // A driven target is corrected below. Dynamic bodies can still rebound
    // after this snapshot and must retain the original readback order.
    const auto movement = b3World_GetBodyEvents(world);
    for (int i = 0; i < movement.moveCount; ++i) {
        const auto &move = movement.moveEvents[i];
        auto *record = static_cast<BodyRecord *>(move.userData);
        if (record && record->options.type == BodyType::kinematic && !record->target) {
            record->actor.pose = toGame(move.transform);
            record->posePending = false;
        }
    }
    const auto contacts = b3World_GetContactEvents(world);
    for (int i = 0; i < contacts.hitCount; ++i) {
        const auto &hit = contacts.hitEvents[i];
        const auto a = b3Shape_GetBody(hit.shapeIdA);
        const auto b = b3Shape_GetBody(hit.shapeIdB);
        const bool aStatic = b3Body_GetType(a) == b3_staticBody;
        const bool bStatic = b3Body_GetType(b) == b3_staticBody;
        if (aStatic == bStatic) continue;
        auto *record = static_cast<BodyRecord *>(b3Body_GetUserData(aStatic ? b : a));
        record->impacts = record->impacts == Impacts::none ? Impacts::isolated : Impacts::multiple;
        record->normal = aStatic ? hit.normal : b3Neg(hit.normal);
    }
    for (auto *record : moving) {
        const auto body = record->body;
        if (record->target && b3Body_IsEnabled(body)) {
            // The target velocity participates in contact solving. Correct
            // integration drift at the end, then stop until the next target.
            b3Body_SetTransform(body, record->target->p, record->target->q);
            b3Body_SetLinearVelocity(body, b3Vec3_zero);
            b3Body_SetAngularVelocity(body, b3Vec3_zero);
            record->actor.pose = toGame(*record->target);
            record->posePending = false;
            record->target.reset();
            continue;
        }
        if (record->options.type == BodyType::kinematic && !record->posePending) continue;
        if (record->options.type == BodyType::dynamic && record->impacts != Impacts::none) {
            reconcile(*record, seconds);
        }
        record->actor.pose = toGame(b3Body_GetTransform(body));
        record->posePending = false;
    }
    checkJoints();
#ifdef DAO_BOX3D_STEP_TRACE
    if (trace) {
        const auto finish = trace.elapsed();
        const auto finishedCpu = trace.threadTime();
        if (preparedCpu >= 0 && integratedCpu >= preparedCpu &&
            gatheredCpu >= integratedCpu && finishedCpu >= gatheredCpu) {
            std::fprintf(stderr, "scene solver_cpu %lld %lld %lld %lld %zu\n",
                         trace.start, trace.start + prepare + integrate + gather + finish,
                         integratedCpu - preparedCpu, finishedCpu - gatheredCpu, moving.size());
        }
        const auto p = b3World_GetProfile(world);
        const auto c = b3World_GetCounters(world);
        // External stages in ns. Box3D returns nested timings in ms.
        std::fprintf(stderr, "scene solver %lld %lld %lld %lld %lld %zu %zu %zu %d %d %d %lld "
                             "%.6f %.6f %.6f %.6f %.6f %.6f\n",
                     trace.start, prepare, integrate, gather, finish, moving.size(), sensors.size(),
                     touching.size(), c.bodyCount, c.shapeCount, c.contactCount,
                     static_cast<long long>(c.byteCount), p.step, p.pairs, p.collide, p.solve, p.sensors, p.refit);
    }
#endif
}

void World::configure(float step, int maxIterations, bool variable)
{
    if (!(step > 0) || !std::isfinite(step) || maxIterations <= 0)
        throw std::invalid_argument("invalid simulation timing");
    impl->step = step;
    impl->iterations = maxIterations;
    impl->variable = variable;
    impl->carry = 0;
}

void World::submit(float seconds)
{
    if (!std::isfinite(seconds) || seconds < 0)
        throw std::invalid_argument("invalid simulation interval");
    impl->simulated = 0;
    impl->events.clear();
    impl->broken.clear();
    if (seconds == 0) return;
    if (impl->variable) {
        impl->stepBodies(seconds);
        impl->simulated = 1;
    } else {
        impl->carry += seconds;
        while (impl->carry >= impl->step && impl->simulated < unsigned(impl->iterations)) {
            impl->stepBodies(impl->step);
            impl->carry -= impl->step;
            ++impl->simulated;
        }
    }
}

unsigned World::finish() { return impl->simulated; }

std::optional<Hit> World::ray(Vec3 start, Vec3 displacement, bool creatureOnly) const
{
    const auto delta = toBox(displacement);
    if (!b3IsValidVec3(toBox(start)) || !b3IsValidVec3(delta) || !(b3LengthSquared(delta) > 0))
        throw std::invalid_argument("invalid ray");
    const auto result = b3World_CastRayClosest(impl->world, toBox(start), delta, query(creatureOnly));
    if (!result.hit) return {};
    const auto &m = QueryAccess::metadata(result.shapeId);
    if (m.type == BodyType::fixed && (m.kind == Kind::mesh || m.kind == Kind::capsule)) {
        const auto hit = QueryAccess::raycast(result.shapeId, toBox(start), delta);
        if (hit.hit)
            return Hit{m.kind, toGame(hit.point), toGame(hit.normal), hit.fraction * b3Length(delta),
                       m.objectId, m.roomId, m.soundMaterial, m.mask, m};
    }
    return Hit{m.kind, toGame(result.point), toGame(result.normal), result.fraction * b3Length(delta),
               m.objectId, m.roomId, m.soundMaterial, m.mask, m};
}

namespace {
struct CampaignRay {
    std::optional<RayLayers> layers;
    b3Vec3 origin, delta;
    float length;
    std::optional<Hit> nearest;

    bool accepts(const ShapeInfo &m) const
    {
        return !layers || ((m.mask & layers->include) && !(m.mask & layers->exclude));
    }

    void consider(const ShapeInfo &m, b3Vec3 point, b3Vec3 normal, float fraction)
    {
        const float distance = fraction * length;
        if (!nearest || distance < nearest->distance)
            nearest = Hit{m.kind, toGame(point), toGame(normal), distance, m.objectId, m.roomId, m.soundMaterial, m.mask, m};
    }

    static float collect(b3ShapeId id, b3Pos point, b3Vec3 normal, float fraction, uint64_t, int, int, void *data)
    {
        auto &ray = *static_cast<CampaignRay *>(data);
        const auto &m = QueryAccess::metadata(id);
        if (!ray.accepts(m)) return -1.f;
        // PhysX 2.8.3 skips an initial overlap with a box. A sphere or
        // capsule containing the origin instead gives a zero-distance hit.
        if (fraction == 0 && m.kind == Kind::box) return -1.f;
        ray.consider(m, point, normal, fraction);
        return fraction;
    }

    // Ground probes often run along the face of a placed box. PhysX first
    // tests the world bounds, then tolerates a gap of about 0.00001 along a
    // parallel local axis. Keep the world bounds and ray length exact.
    static bool parallelFace(b3ShapeId id, void *data)
    {
        auto &ray = *static_cast<CampaignRay *>(data);
        const auto &m = QueryAccess::metadata(id);
        if (m.kind != Kind::box || !ray.accepts(m)) return true;
        const auto body = b3Shape_GetBody(id);
        if (b3Body_GetType(body) != b3_staticBody) return true;
        const auto &shape = QueryAccess::shape(id);
        const auto pose = b3MulTransforms(b3Body_GetTransform(body), transform(shape.local));
        const auto v = shape.extents;
        const auto box = b3MakeBoxHull(v.x, v.y, v.z);
        const auto *hull = &box.base;
        const auto bounds = b3ComputeHullAABB(hull, pose);
        if (ray.origin.x < bounds.lowerBound.x || ray.origin.x > bounds.upperBound.x ||
            ray.origin.y < bounds.lowerBound.y || ray.origin.y > bounds.upperBound.y)
            return true;

        auto start = b3InvTransformPoint(pose, ray.origin);
        const auto direction = b3InvRotateVector(pose.q, ray.delta);
        bool adjusted = false;
        auto snap = [&](float &p, float d, float lo, float hi) {
            if (std::abs(d) > 1.e-6f * ray.length || (p >= lo && p <= hi)) return;
            const float v = std::clamp(p, lo, hi);
            if (std::abs(p - v) <= 1.e-5f) {
                adjusted = true;
                p = v;
            }
        };
        const auto &a = hull->aabb;
        snap(start.x, direction.x, a.lowerBound.x, a.upperBound.x);
        snap(start.y, direction.y, a.lowerBound.y, a.upperBound.y);
        snap(start.z, direction.z, a.lowerBound.z, a.upperBound.z);
        if (adjusted) {
            const b3RayCastInput input{start, direction, 1.f};
            const auto hit = b3RayCastHull(hull, &input);
            if (hit.hit && hit.fraction > 0)
                ray.consider(m, b3MulAdd(ray.origin, hit.fraction, ray.delta),
                             b3RotateVector(pose.q, hit.normal), hit.fraction);
        }
        return true;
    }
};
} // namespace

std::optional<Hit> World::campaignRay(Vec3 start, Vec3 displacement, std::optional<RayLayers> layers,
                                      std::optional<Hit> *unadjusted) const
{
    if (unadjusted) unadjusted->reset();
    const auto delta = toBox(displacement);
    if (!b3IsValidVec3(toBox(start)) || !b3IsValidVec3(delta) || !(b3LengthSquared(delta) > 0))
        throw std::invalid_argument("invalid ray");
    if (layers && (!(layers->include & ~layers->exclude) || !layers->groups)) return {};
    auto filter = query(false);
    if (layers) filter.maskBits = layers->groups;
    CampaignRay ray{layers, toBox(start), delta, b3Length(delta), {}};
    b3World_CastRay(impl->world, ray.origin, delta, filter, CampaignRay::collect, &ray);
    if (unadjusted) *unadjusted = ray.nearest;
    if (delta.x == 0 && delta.y == 0 && (!ray.nearest || ray.nearest->distance > 0)) {
        // Only inspect candidates up to the first accepted surface.
        const float end = ray.nearest ? ray.nearest->distance / ray.length : 1.f;
        const auto last = b3MulAdd(ray.origin, end, delta);
        const b3AABB line{b3Min(ray.origin, last), b3Max(ray.origin, last)};
        b3World_OverlapAABB(impl->world, line, filter, CampaignRay::parallelFace, &ray);
    }
    return ray.nearest;
}

} // namespace dao::collision
