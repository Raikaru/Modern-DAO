#include "world_internal.h"
#include <Port/PhysicsSettings.h>
#include <box3d/constants.h>
#include <algorithm>

#include <cmath>
#include <deque>
#include <stdexcept>

namespace dao::collision {
using namespace detail;
namespace {
namespace settings = dao::port::physics;
using MeshPtr = std::unique_ptr<b3MeshData, decltype(&b3DestroyMesh)>;

b3Transform transform(const Pose &pose)
{
    b3Matrix3 axes{toBox(pose.right), toBox(pose.forward), toBox(pose.up)};
    return {toBox(pose.position), b3NormalizeQuat(b3MakeQuatFromMatrix(&axes))};
}

constexpr uint32_t disableContact = 1 << 4;
constexpr uint32_t disableRaycast = 1 << 6;
constexpr uint32_t disableSceneQuery = 1 << 14;
constexpr uint32_t triggerFlags = 7;

constexpr float bounceSpeed = 2.f;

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

struct Metadata {
    Kind kind;
    int32_t object, room, sound;
    uint32_t mask;
    size_t dynamicIndex;
};

MeshPtr buildMesh(const Mesh &source)
{
    std::vector<b3Vec3> points;
    points.reserve(source.points.size());
    for (Vec3 v : source.points) points.push_back(toBox(v));
    auto indices = source.indices;
    if (points.size() < 3 || indices.empty() || indices.size() % 3)
        throw std::invalid_argument("incomplete triangle mesh");
    for (int32_t i : indices)
        if (i < 0 || size_t(i) >= points.size()) throw std::invalid_argument("mesh index outside vertex buffer");
    b3MeshDef def{};
    def.vertices = points.data();
    def.vertexCount = int(points.size());
    def.indices = indices.data();
    def.triangleCount = int(indices.size() / 3);
    def.clockWiseWinding = source.flipNormals;
    def.identifyEdges = true;
    MeshPtr mesh(b3CreateMesh(&def, nullptr, 0), b3DestroyMesh);
    if (!mesh) throw std::runtime_error("Box3D rejected mesh");
    return mesh;
}
} // namespace

struct World::Impl {
    b3WorldId world = b3_nullWorldId;
    std::vector<MeshPtr> meshes;
    std::deque<Metadata> records;
    std::vector<b3BodyId> dynamics;
    float step = settings::maxStep, carry = 0;
    int iterations = settings::maxIterations;
    bool variable = false;
    unsigned simulated = 0;

    Impl()
    {
        auto def = b3DefaultWorldDef();
        def.gravity = {0, 0, settings::gravity};
        // The SDK reports -2 for the approach speed. Box3D takes a magnitude.
        def.restitutionThreshold = bounceSpeed;
        def.enableContinuous = false;
        def.hitEventThreshold = bounceSpeed;
        world = b3CreateWorld(&def);
        if (B3_IS_NULL(world)) throw std::runtime_error("Box3D world creation failed");
        b3World_SetPreSolveCallback(world, chooseContact, nullptr);
    }

    ~Impl()
    {
        // Mesh shapes retain pointers into meshes until the world is destroyed.
        b3DestroyWorld(world);
    }

    struct Before {
        b3Pos position;
        b3Vec3 velocity;
        b3Quat rotation;
        b3Vec3 spin;
        b3Vec3 normal{};
        int contacts = 0;
    };
    std::vector<Before> before;

    void stepBodies(float seconds)
    {
        // The old solver applies gravity before restitution and advances the
        // pose with the rebounding velocity during the impact step. Box3D
        // applies restitution at the end. Reconcile only isolated, linear
        // impacts against static scenery. Let the solver handle torque,
        // multiple simultaneous impacts and body-to-body momentum transfer.
        if (b3World_GetAwakeBodyCount(world) == 0) {
            b3World_Step(world, seconds, 1);
            return;
        }
        before.clear();
        before.reserve(dynamics.size());
        for (const auto body : dynamics)
            before.push_back({b3Body_GetPosition(body), b3Body_GetLinearVelocity(body),
                              b3Body_GetRotation(body), b3Body_GetAngularVelocity(body)});
        b3World_Step(world, seconds, 1);
        const auto events = b3World_GetContactEvents(world);
        if (!events.hitCount) return;
        for (int i = 0; i < events.hitCount; ++i) {
            const auto &hit = events.hitEvents[i];
            const auto a = b3Shape_GetBody(hit.shapeIdA);
            const auto b = b3Shape_GetBody(hit.shapeIdB);
            const bool aStatic = b3Body_GetType(a) == b3_staticBody;
            const bool bStatic = b3Body_GetType(b) == b3_staticBody;
            if (aStatic == bStatic) continue;
            const auto shape = aStatic ? hit.shapeIdB : hit.shapeIdA;
            const auto *tag = static_cast<const Metadata *>(b3Shape_GetUserData(shape));
            auto &previous = before.at(tag->dynamicIndex);
            ++previous.contacts;
            previous.normal = aStatic ? hit.normal : b3Neg(hit.normal);
        }
        for (size_t i = 0; i < dynamics.size(); ++i) {
            const auto &old = before[i];
            const auto body = dynamics[i];
            if (old.contacts != 1) continue;
            const auto n = old.normal;
            const float incoming = b3Dot(old.velocity, n) + seconds * settings::gravity * n.z;
            const auto velocity = b3Body_GetLinearVelocity(body);
            if (incoming >= -bounceSpeed || b3Dot(velocity, n) <= 0) continue;
            // Reject impacts that put a significant share of the incoming
            // normal energy into spin. This keeps the check independent of
            // mass, body size and drop speed.
            const auto spin = b3InvRotateVector(b3Body_GetRotation(body), b3Body_GetAngularVelocity(body));
            const auto inertia = b3Body_GetLocalRotationalInertia(body);
            if (b3Dot(spin, b3MulMV(inertia, spin)) > .001f * b3Body_GetMass(body) * incoming * incoming)
                continue;
            const float rebound = -settings::restitution * incoming;
            const auto position = b3Body_GetPosition(body);
            const float traveled = b3Dot(b3Sub(position, old.position), n);
            const float correction = seconds * rebound - traveled;
            b3ContactData contacts[2]{};
            if (b3Body_GetContactData(body, contacts, 2) != 1 || contacts[0].manifoldCount != 1)
                continue;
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
                b3Body_SetTransform(body, b3MulAdd(old.position, seconds * rebound, n), old.rotation);
                continue;
            }
            b3Body_SetLinearVelocity(body, b3MulAdd(velocity, rebound - b3Dot(velocity, n), n));
            b3Body_SetTransform(body, b3MulAdd(position, correction, n), b3Body_GetRotation(body));
        }
    }

    void geometry(b3BodyId body, const Shape &shape, const b3ShapeDef &def, float skin)
    {
        const auto inset = [skin](float size) {
            return std::max(size - skin, .2f * B3_LINEAR_SLOP);
        };
        b3ShapeId id = b3_nullShapeId;
        switch (shape.kind) {
        case Kind::box: {
            const Vec3 v = shape.extents;
            const auto box = b3MakeBoxHull(inset(v.x), inset(v.y), inset(v.z));
            id = b3CreateHullShape(body, &def, &box.base);
            break;
        }
        case Kind::sphere: {
            const b3Sphere sphere{{}, inset(shape.radius)};
            id = b3CreateSphereShape(body, &def, &sphere);
            break;
        }
        case Kind::capsule: {
            const float half = .5f * shape.height;
            const b3Capsule capsule{{0, -half, 0}, {0, half, 0}, inset(shape.radius)};
            id = b3CreateCapsuleShape(body, &def, &capsule);
            break;
        }
        case Kind::mesh:
            id = b3CreateMeshShape(body, &def, meshes.at(shape.mesh).get(), {1, 1, 1});
            break;
        }
        if (B3_IS_NULL(id)) throw std::runtime_error("Box3D shape creation failed");
    }

    void add(const Actor &actor, const Shape &shape, const Vec3 *velocity = nullptr)
    {
        // Mesh instances have no separate local transform in this API.
        // A static body at the composed pose works for all four shape types.
        const b3Transform pose = b3MulTransforms(transform(actor.pose), transform(shape.local));
        auto bodyDef = b3DefaultBodyDef();
        bodyDef.position = pose.p;
        bodyDef.rotation = b3NormalizeQuat(pose.q);
        if (velocity) {
            bodyDef.type = b3_dynamicBody;
            bodyDef.linearVelocity = toBox(*velocity);
        }
        const auto body = b3CreateBody(world, &bodyDef);
        if (B3_IS_NULL(body)) throw std::runtime_error("Box3D body creation failed");

        records.push_back({shape.kind, actor.objectId, actor.roomId, actor.soundMaterial, shape.mask, dynamics.size()});
        auto def = b3DefaultShapeDef();
        def.userData = &records.back();
        def.baseMaterial.friction = settings::friction;
        def.baseMaterial.restitution = settings::restitution;
        def.baseMaterial.userMaterialId = shape.material;
        if (shape.group >= 32) throw std::invalid_argument("invalid shape group");
        def.filter.categoryBits = settings::groupBit(shape.group);
        def.enablePreSolveEvents = velocity != nullptr;
        def.enableHitEvents = velocity != nullptr;
        def.enableSpeculativeContact = false;
        def.filter.maskBits = (shape.flags & (triggerFlags | disableContact)) ? 0 : settings::contacts(shape.group);
        if (!(shape.flags & disableSceneQuery)) {
            if (!(shape.flags & disableRaycast)) def.filter.maskBits |= rayBit;
            if (!(shape.flags & triggerFlags) &&
                (def.filter.categoryBits & settings::movementMask) &&
                (shape.mask & settings::movementMask))
                def.filter.maskBits |= movementBit;
        }
        // The SDK lets a pair penetrate by the sum of their two skin
        // widths. Keep the outer shape for queries and mass. A second,
        // massless shape handles contacts at the inset surface.
        geometry(body, shape, def, 0);
        if (!(shape.flags & (triggerFlags | disableContact)) && settings::contacts(shape.group)) {
            def.enableHitEvents = false;
            def.density = 0;
            def.updateBodyMass = false;
            def.filter.categoryBits <<= 32;
            def.filter.maskBits = uint64_t{settings::contacts(shape.group)} << 32;
            const float skin = shape.skin < 0 ? settings::collisionSkin : shape.skin;
            if (shape.kind == Kind::mesh) {
                def.filter.categoryBits = meshBit;
                geometry(body, shape, def, 0);
            } else {
                geometry(body, shape, def, skin);
                if (velocity && !meshes.empty()) {
                    // Triangles have no thickness, so take both skins off
                    // the moving primitive for mesh contacts only.
                    def.filter.maskBits = meshBit;
                    geometry(body, shape, def, skin + settings::collisionSkin);
                }
            }
        }
        if (velocity) dynamics.push_back(body);
    }
};

World::World(const Area &area) : impl(std::make_unique<Impl>())
{
    for (const Mesh &mesh : area.meshes) impl->meshes.emplace_back(buildMesh(mesh));
    for (const Actor &actor : area.actors)
        for (const Shape &shape : actor.shapes)
            impl->add(actor, shape);
}

World::~World() = default;
size_t World::shapeCount() const { return impl->records.size(); }

size_t World::spawn(const Shape &shape, Vec3 position, Vec3 velocity)
{
    if (shape.kind == Kind::mesh || shape.group >= 32 || !b3IsValidVec3(toBox(position)) ||
        !b3IsValidVec3(toBox(velocity)))
        throw std::invalid_argument("unsupported dynamic shape");
    Actor actor;
    actor.pose.position = position;
    impl->add(actor, shape, &velocity);
    return impl->dynamics.size() - 1;
}

BodyState World::state(size_t index) const
{
    const auto body = impl->dynamics.at(index);
    return {toGame(b3Body_GetPosition(body)), toGame(b3Body_GetLinearVelocity(body)), !b3Body_IsAwake(body)};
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
    const auto &m = *static_cast<const Metadata *>(b3Shape_GetUserData(result.shapeId));
    return Hit{m.kind, toGame(result.point), toGame(result.normal), result.fraction * b3Length(delta),
               m.object, m.room, m.sound, m.mask};
}

namespace {
struct CampaignRay {
    std::optional<RayLayers> layers;
    b3Vec3 origin, delta;
    float length;
    std::optional<Hit> nearest;

    bool accepts(const Metadata &m) const
    {
        return !layers || ((m.mask & layers->include) && !(m.mask & layers->exclude));
    }

    void consider(const Metadata &m, b3Vec3 point, b3Vec3 normal, float fraction)
    {
        const float distance = fraction * length;
        if (!nearest || distance < nearest->distance)
            nearest = Hit{m.kind, toGame(point), toGame(normal), distance, m.object, m.room, m.sound, m.mask};
    }

    static float collect(b3ShapeId id, b3Pos point, b3Vec3 normal, float fraction, uint64_t, int, int, void *data)
    {
        auto &ray = *static_cast<CampaignRay *>(data);
        const auto &m = *static_cast<const Metadata *>(b3Shape_GetUserData(id));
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
        const auto &m = *static_cast<const Metadata *>(b3Shape_GetUserData(id));
        if (m.kind != Kind::box || !ray.accepts(m)) return true;
        const auto body = b3Shape_GetBody(id);
        if (b3Body_GetType(body) != b3_staticBody) return true;
        const auto pose = b3Body_GetTransform(body);
        const auto *hull = b3Shape_GetHull(id);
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

Motion World::move(settings::Capsule capsule, Vec3 center, float dx, float dy) const
{
    return detail::move(impl->world, capsule, center, dx, dy);
}

} // namespace dao::collision
