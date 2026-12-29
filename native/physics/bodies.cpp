#include "bodies_internal.h"
#include <box3d/constants.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::collision {
using namespace detail;
namespace settings = port::physics;
namespace {
// Shape flags in the static stream and game shape descriptors.
constexpr uint32_t disableContact = 1 << 4;
// Bit 5 requests triangle feature indices. Bit 12 suppresses impulses.
constexpr uint32_t disableResponse = 1 << 12;
constexpr uint32_t disableRaycast = 1 << 6;
constexpr uint32_t disableSceneQuery = 1 << 14;
constexpr uint64_t insetBit = uint64_t{1} << 32;
constexpr uint64_t meshBit = uint64_t{1} << 33;
constexpr uint64_t meshInsetBit = uint64_t{1} << 34;
constexpr uint64_t refreshBit = uint64_t{1} << 63; // reserved, never a shape category

// Box3D's mixing callbacks receive only coefficients and 64-bit IDs. Keep
// the game's 32-bit index intact and encode the two rules above it so a
// solver worker never needs the scene's mutable material registry.
constexpr unsigned frictionShift = 32, restitutionShift = 40;

uint64_t solverMaterial(const Shape &shape)
{
    uint64_t id = shape.material;
    if (shape.surface) {
        id |= uint64_t(shape.surface->frictionMode) << frictionShift;
        id |= uint64_t(shape.surface->restitutionMode) << restitutionShift;
    }
    return id;
}

float mix(float a, uint64_t idA, float b, uint64_t idB, unsigned shift)
{
    const auto mode = std::max(uint8_t(idA >> shift), uint8_t(idB >> shift));
    switch (CombineMode(mode)) {
    case CombineMode::minimum: return std::min(a, b);
    case CombineMode::multiply: return a * b;
    case CombineMode::maximum: return std::max(a, b);
    default: return .5f * (a + b);
    }
}

void checkVector(Vec3 v)
{
    if (!b3IsValidVec3(toBox(v))) throw std::invalid_argument("invalid physics vector");
}

void checkGroup(unsigned group)
{
    if (group >= 32) throw std::invalid_argument("invalid collision group");
}

bool sensor(const ShapeInfo &info)
{
    return (info.flags & (triggerFlags | disableResponse)) || (info.actorFlags & actorDisableResponse);
}

bool collides(const ShapeInfo &info)
{
    return !(info.flags & disableContact) && !(info.actorFlags & actorDisableContact);
}

// Box3D rejects pairs with equal negative group indices before consulting
// the game filter. Two solids in this subset cannot collide because neither
// is dynamic. Every other pair must include a trigger. A sensor representing
// disabled response is still an ordinary contact and cannot join this set.
int selfTriggerGroup(const ShapeInfo &info, bool reportSelf)
{
    if (reportSelf || !info.hasUserData || info.objectId <= 0) return 0;
    if (info.flags & triggerFlags) return -info.objectId;
    if (info.type == BodyType::dynamic || sensor(info)) return 0;
    return -info.objectId;
}

void updateTriggerGroup(ShapeRecord &shape, bool reportSelf)
{
    auto filter = b3Shape_GetFilter(shape.exterior);
    filter.groupIndex = selfTriggerGroup(shape.info, reportSelf);
    // Only sensor eligibility changes. Preserve the proxy and any contacts.
    b3Shape_SetFilter(shape.exterior, filter, false);
}

b3Filter exteriorFilter(const ShapeInfo &info, uint32_t contacts, bool reportSelf)
{
    auto filter = b3DefaultFilter();
    filter.groupIndex = selfTriggerGroup(info, reportSelf);
    filter.categoryBits = settings::groupBit(info.group);
    filter.maskBits = collides(info) ? contacts : 0;
    if (!(info.flags & disableSceneQuery)) {
        filter.maskBits |= sceneBit;
        if (!(info.flags & disableRaycast)) filter.maskBits |= rayBit;
        if (!(info.flags & triggerFlags) && (filter.categoryBits & settings::movementMask) &&
            (info.mask & settings::movementMask))
            filter.maskBits |= movementBit;
    }
    return filter;
}

b3BodyType bodyType(BodyType type)
{
    switch (type) {
    case BodyType::fixed: return b3_staticBody;
    case BodyType::dynamic: return b3_dynamicBody;
    case BodyType::kinematic: return b3_kinematicBody;
    }
    throw std::invalid_argument("invalid body type");
}

void validate(const Shape &shape, const Slots<MeshRecord> &meshes, size_t hullCount, BodyType type)
{
    checkGroup(shape.group);
    if (!std::isfinite(shape.skin)) throw std::invalid_argument("invalid shape skin");
    if (shape.surface && !shape.surface->valid()) throw std::invalid_argument("invalid shape material");
    switch (shape.kind) {
    case Kind::box:
        checkVector(shape.extents);
        if (shape.extents.x > 0 && shape.extents.y > 0 && shape.extents.z > 0) return;
        break;
    case Kind::capsule:
        if (!(std::isfinite(shape.height) && shape.height >= 0)) break;
        [[fallthrough]];
    case Kind::sphere:
        if (std::isfinite(shape.radius) && shape.radius > 0) return;
        break;
    case Kind::convex:
        if (shape.mesh >= hullCount) throw std::invalid_argument("unknown convex hull");
        return;
    case Kind::mesh:
        if (type == BodyType::dynamic) throw std::invalid_argument("triangle mesh has no dynamic mass");
        if (!meshes.find(shape.mesh)) throw std::invalid_argument("unknown triangle mesh");
        return;
    }
    throw std::invalid_argument("invalid primitive geometry");
}

MeshPtr buildMesh(std::vector<b3Vec3> &points, std::vector<int32_t> &indices, bool flip)
{
    if (points.size() < 3 || points.size() > INT32_MAX || indices.empty() ||
        indices.size() % 3 || indices.size() > INT32_MAX)
        throw std::invalid_argument("invalid triangle mesh dimensions");
    for (int32_t i : indices)
        if (i < 0 || size_t(i) >= points.size()) throw std::invalid_argument("mesh index outside vertex buffer");
    b3MeshDef def{};
    def.vertices = points.data();
    def.vertexCount = int(points.size());
    def.indices = indices.data();
    def.triangleCount = int(indices.size() / 3);
    def.clockWiseWinding = flip;
    def.identifyEdges = true;
    MeshPtr mesh(b3CreateMesh(&def, nullptr, 0), b3DestroyMesh);
    if (!mesh) throw std::runtime_error("Box3D rejected mesh");
    return mesh;
}

// Box3D meshes support a scale but no per-shape transform. Bake the instance's
// local pose once when it differs from the actor origin. The input triangles
// have already been put in canonical winding order by b3CreateMesh.
MeshPtr transformMesh(const b3MeshData *source, b3Transform local)
{
    const auto *vertices = b3GetMeshVertices(source);
    const auto *triangles = b3GetMeshTriangles(source);
    std::vector<b3Vec3> points;
    std::vector<int32_t> indices;
    points.reserve(source->vertexCount);
    indices.reserve(3 * size_t(source->triangleCount));
    for (int i = 0; i < source->vertexCount; ++i)
        points.push_back(b3TransformPoint(local, vertices[i]));
    for (int i = 0; i < source->triangleCount; ++i) {
        const auto &t = triangles[i];
        indices.insert(indices.end(), {t.index1, t.index2, t.index3});
    }
    return buildMesh(points, indices, false);
}

b3ShapeId geometry(b3BodyId body, const Shape &shape, const b3ShapeDef &def, b3Transform local,
                   const b3MeshData *mesh, const b3HullData *hull, float skin)
{
    const auto inset = [skin](float size) { return std::max(size - skin, .2f * B3_LINEAR_SLOP); };
    b3ShapeId id{};
    switch (shape.kind) {
    case Kind::box: {
        const Vec3 v = shape.extents;
        const auto box = b3MakeBoxHull(inset(v.x), inset(v.y), inset(v.z));
        if (b3LengthSquared(local.p) == 0 && b3LengthSquared(local.q.v) == 0)
            id = b3CreateHullShape(body, &def, &box.base);
        else
            id = b3CreateTransformedHullShape(body, &def, &box.base, local, b3Vec3_one);
        break;
    }
    case Kind::sphere: {
        const b3Sphere sphere{local.p, inset(shape.radius)};
        id = b3CreateSphereShape(body, &def, &sphere);
        break;
    }
    case Kind::capsule: {
        const auto half = b3RotateVector(local.q, {0, .5f * shape.height, 0});
        const b3Capsule capsule{b3Sub(local.p, half), b3Add(local.p, half), inset(shape.radius)};
        id = b3CreateCapsuleShape(body, &def, &capsule);
        break;
    }
    case Kind::convex: {
        // Preserve the exterior and shrink only the contact copy toward
        // its own centroid. Use the inscribed radius to avoid inversion.
        float scale = 1;
        if (skin > 0 && hull->innerRadius > 0) {
            scale = std::min(1.f, inset(hull->innerRadius) / hull->innerRadius);
            local.p = b3MulAdd(local.p, 1 - scale, b3RotateVector(local.q, hull->center));
        }
        id = b3CreateTransformedHullShape(body, &def, hull, local, {scale, scale, scale});
        break;
    }
    case Kind::mesh:
        id = b3CreateMeshShape(body, &def, mesh, b3Vec3_one);
        break;
    }
    if (B3_IS_NULL(id)) throw std::runtime_error("Box3D shape creation failed");
    return id;
}

void updateMass(BodyRecord &record)
{
    b3Body_ApplyMassFromShapes(record.body);
    if (record.options.type != BodyType::dynamic || !record.options.mass) return;
    auto data = b3Body_GetMassData(record.body);
    if (!(data.mass > 0)) throw std::invalid_argument("dynamic body has no mass");
    data.inertia = b3MulSM(record.options.mass / data.mass, data.inertia);
    data.mass = record.options.mass;
    b3Body_SetMassData(record.body, data);
}

void setMoving(std::vector<BodyRecord *> &moving, BodyRecord &body, bool active)
{
    if (active) moving.push_back(&body);
    else moving.erase(std::remove(moving.begin(), moving.end(), &body), moving.end());
}
} // namespace

b3Transform detail::transform(const Pose &pose)
{
    checkVector(pose.position);
    const b3Matrix3 axes{toBox(pose.right), toBox(pose.forward), toBox(pose.up)};
    if (!b3IsValidMatrix3(axes) || std::abs(b3LengthSquared(axes.cx) - 1) > .01f ||
        std::abs(b3LengthSquared(axes.cy) - 1) > .01f || std::abs(b3LengthSquared(axes.cz) - 1) > .01f ||
        std::abs(b3Dot(axes.cx, axes.cy)) > .01f || std::abs(b3Dot(axes.cx, axes.cz)) > .01f ||
        std::abs(b3Dot(axes.cy, axes.cz)) > .01f || b3Det(axes) < .99f)
        throw std::invalid_argument("invalid physics rotation");
    return {toBox(pose.position), b3NormalizeQuat(b3MakeQuatFromMatrix(&axes))};
}

Pose detail::toGame(b3Transform pose)
{
    const auto axes = b3MakeMatrixFromQuat(pose.q);
    return {toGame(axes.cx), toGame(axes.cy), toGame(axes.cz), toGame(pose.p)};
}

b3WorldId QueryAccess::world(const World &world) { return world.impl->world; }

const ShapeInfo &QueryAccess::metadata(b3ShapeId id)
{
    return static_cast<const ShapeRecord *>(b3Shape_GetUserData(id))->info;
}

const Shape &QueryAccess::shape(b3ShapeId id)
{
    return *static_cast<const ShapeRecord *>(b3Shape_GetUserData(id))->source;
}

// Work in the capsule's original local frame. Long rays grazing a
// nearly parallel cylinder amplify single-precision projection errors.
// A capsule is the union of a finite cylinder and its two end spheres.
static b3CastOutput castCapsule(b3Transform pose, b3Vec3 origin, b3Vec3 path, double radius, double half)
{
    const auto basis = b3MakeMatrixFromQuat(pose.q);
    const auto dot = [](b3Vec3 axis, b3Vec3 point, b3Vec3 offset) {
        return axis.x * (double(point.x) - offset.x) + axis.y * (double(point.y) - offset.y) +
               axis.z * (double(point.z) - offset.z);
    };
    const double x = dot(basis.cx, origin, pose.p), y = dot(basis.cy, origin, pose.p);
    const double z = dot(basis.cz, origin, pose.p);
    const double dx = dot(basis.cx, path, {}), dy = dot(basis.cy, path, {}), dz = dot(basis.cz, path, {});
    const double axial = y - std::clamp(y, -half, half);
    const double radial = x * x + z * z - radius * radius;
    b3CastOutput hit{};
    if (radial + axial * axial <= 0) {
        hit.hit = true;
        return hit;
    }

    double first = 1;
    auto test = [&](double a, double b, double c, bool cylinder) {
        if (a <= 0 || b >= 0 || c < 0) return;
        const double disc = b * b - a * c;
        if (disc < 0) return;
        // Use the conjugate of the near root to avoid cancellation.
        const double t = c / (std::sqrt(disc) - b);
        if (t > first || (cylinder && std::abs(y + t * dy) > half)) return;
        first = t;
        hit.hit = true;
    };
    const double a = dx * dx + dz * dz, b = x * dx + z * dz;
    test(a, b, radial, true);
    for (double offset : {y - half, y + half})
        test(a + dy * dy, b + offset * dy, radial + offset * offset, false);
    if (hit.hit) {
        const double h = y + first * dy;
        hit.fraction = float(first);
        hit.normal = b3Normalize({float(x + first * dx), float(h - std::clamp(h, -half, half)), float(z + first * dz)});
    }
    return hit;
}

b3CastOutput QueryAccess::raycast(b3ShapeId id, b3Vec3 origin, b3Vec3 displacement)
{
    const auto &part = *static_cast<const ShapeRecord *>(b3Shape_GetUserData(id));
    const auto &s = *part.source;
    if (part.info.type != BodyType::fixed || s.kind == Kind::convex)
        return b3Shape_RayCast(id, origin, displacement);

    // Ray/triangle and ray/capsule tests are sensitive to round-off when
    // their endpoints have large local offsets. Test in the original
    // geometry frame. The body in the solver still owns the whole compound.
    auto pose = b3MulTransforms(b3Body_GetTransform(b3Shape_GetBody(id)), transform(s.local));
    pose.q = b3NormalizeQuat(pose.q);
    const b3RayCastInput ray{b3InvTransformPoint(pose, origin), b3InvRotateVector(pose.q, displacement), 1};
    b3CastOutput hit{};
    switch (s.kind) {
    case Kind::mesh: {
        const b3Mesh mesh{part.originalMesh, b3Vec3_one};
        hit = b3RayCastMesh(&mesh, &ray);
        break;
    }
    case Kind::box: {
        const auto box = b3MakeBoxHull(s.extents.x, s.extents.y, s.extents.z);
        hit = b3RayCastHull(&box.base, &ray);
        break;
    }
    case Kind::capsule:
        if (s.height > B3_LINEAR_SLOP) {
            hit = castCapsule(pose, origin, displacement, s.radius, .5 * s.height);
            break;
        }
        [[fallthrough]];
    case Kind::sphere: {
        const b3Sphere sphere{{}, s.radius};
        hit = b3RayCastSphere(&sphere, &ray);
        break;
    }
    case Kind::convex: break;
    }
    hit.point = b3MulAdd(origin, hit.fraction, displacement);
    hit.normal = b3RotateVector(pose.q, hit.normal);
    return hit;
}

bool SurfaceMaterial::valid() const
{
    return std::isfinite(friction) && friction >= 0 && std::isfinite(restitution) &&
           restitution >= 0 && restitution <= 1 &&
           frictionMode <= CombineMode::maximum && restitutionMode <= CombineMode::maximum;
}

float detail::mixFriction(float a, uint64_t idA, float b, uint64_t idB)
{
    return mix(a, idA, b, idB, frictionShift);
}

float detail::mixRestitution(float a, uint64_t idA, float b, uint64_t idB)
{
    return mix(a, idA, b, idB, restitutionShift);
}

BodyRecord &World::Impl::get(BodyId id) const
{
    auto *body = bodies.find(id);
    if (!body) throw std::out_of_range("unknown body");
    return *body;
}

void World::Impl::releaseMesh(size_t id)
{
    auto *record = meshes.find(id);
    if (!record) throw std::logic_error("mesh registration already released");
    if (--record->references == 0) meshes.erase(id);
}

void World::Impl::detach(ShapeRecord &part, bool bodyDestroyed)
{
    sensors.erase(&part);
    if (!bodyDestroyed) {
        for (auto id : {part.exterior, part.inset, part.meshInset})
            if (B3_IS_NON_NULL(id)) b3DestroyShape(id, false);
    }
    if (part.originalMesh) releaseMesh(part.source->mesh);
}

bool World::Impl::filter(b3ShapeId a, b3ShapeId b, void *context)
{
    const auto &self = *static_cast<const Impl *>(context);
    const auto &first = QueryAccess::metadata(a);
    const auto &second = QueryAccess::metadata(b);
    // This runs before the sensor narrow phase. A controller can overlap
    // dozens of shapes on its own animated model. Do not use sentinel IDs
    // to group unrelated scenery, or drop physical contacts or queries.
    if (!self.selfTriggerEvents && ((first.flags | second.flags) & triggerFlags) &&
        first.hasUserData && second.hasUserData && first.objectId != -1 && first.objectId != 0 &&
        first.objectId == second.objectId)
        return false;
    return collides(first) && collides(second) &&
           (self.groups[first.group] & settings::groupBit(second.group)) &&
           !self.ignored.count(std::minmax(first.body, second.body));
}

void World::Impl::attach(BodyRecord &body, ShapeRecord &record)
{
    const auto &shape = *record.source;
    const auto local = transform(shape.local);
    const b3HullData *hull = shape.kind == Kind::convex ? hulls.at(shape.mesh).get() : nullptr;
    const b3MeshData *mesh = nullptr;
    if (shape.kind == Kind::mesh) {
        auto *registration = meshes.find(shape.mesh);
        if (!registration) throw std::invalid_argument("unknown triangle mesh");
        ++registration->references;
        mesh = record.originalMesh = registration->geometry.get();
        if (!record.localMesh && (b3LengthSquared(local.p) || b3LengthSquared(local.q.v)))
            record.localMesh = transformMesh(mesh, local);
        if (record.localMesh) mesh = record.localMesh.get();
    }

    auto def = b3DefaultShapeDef();
    def.userData = &record;
    def.baseMaterial.friction = shape.surface ? shape.surface->friction : body.options.friction;
    def.baseMaterial.restitution = shape.surface ? shape.surface->restitution : body.options.restitution;
    def.baseMaterial.userMaterialId = solverMaterial(shape);
    def.updateBodyMass = false;
    def.density = record.info.shape < body.baseShapes ? body.options.density : 0;
    def.isSensor = sensor(record.info);
    def.enableSensorEvents = true;
    def.enableCustomFiltering = true;
    def.enablePreSolveEvents = !def.isSensor;
    def.enableHitEvents = !def.isSensor;
    def.enableSpeculativeContact = false;
    def.filter = exteriorFilter(record.info, groups[shape.group], selfTriggerEvents);
    record.exterior = geometry(body.body, shape, def, local, mesh, hull, 0);
    if (def.isSensor) {
        sensors.insert(&record);
        return;
    }

    // Keep the real surface for queries, mass and high-speed impacts.
    // Slow contacts use a second, massless surface inset by the skin.
    // A triangle has no thickness, so remove both skins on its visitor.
    def.density = 0;
    def.enableHitEvents = false;
    def.enableSensorEvents = false;
    def.filter.groupIndex = 0;
    def.filter.categoryBits = mesh ? meshBit : insetBit;
    def.filter.maskBits = mesh ? meshInsetBit : insetBit;
    const float skin = shape.skin < 0 ? settings::collisionSkin : shape.skin;
    record.inset = geometry(body.body, shape, def, local, mesh, hull, skin);
    if (!mesh && body.options.type != BodyType::fixed) {
        def.filter.categoryBits = meshInsetBit;
        def.filter.maskBits = meshBit;
        record.meshInset = geometry(body.body, shape, def, local, mesh, hull, skin + settings::collisionSkin);
    }
}

void World::Impl::rebuild(BodyRecord &body, ShapeRecord &record, const Shape &shape)
{
    // Prepare the new surfaces first so invalid geometry cannot orphan a
    // controller, detach its joints, or leave stale query handles.
    ShapeRecord next;
    next.info = record.info;
    next.creationOrder = record.creationOrder;
    next.info.kind = shape.kind;
    next.source = &shape;
    try {
        attach(body, next);
    } catch (...) {
        detach(next);
        updateMass(body);
        throw;
    }
    detach(record);
    record = std::move(next);
    auto &source = body.actor.shapes[record.info.shape];
    source = shape;
    record.source = &source;
    for (auto id : {record.exterior, record.inset, record.meshInset})
        if (B3_IS_NON_NULL(id)) b3Shape_SetUserData(id, &record);
    if (sensors.erase(&next)) sensors.insert(&record);
    updateMass(body);
}

void World::Impl::refilter(BodyRecord &body, ShapeRecord &record, bool refresh)
{
    // Box3D sets the sensor role at shape creation. Changing it requires
    // replacing only this shape's surfaces, preserving the body and joints.
    if (sensor(record.info) != b3Shape_IsSensor(record.exterior) ||
        (!sensor(record.info) && record.info.kind != Kind::mesh &&
         (body.options.type != BodyType::fixed) != bool(B3_IS_NON_NULL(record.meshInset)))) {
        rebuild(body, record, *record.source);
        return;
    }

    const auto exterior = exteriorFilter(record.info, groups[record.info.group], selfTriggerEvents);
    for (auto id : {record.exterior, record.inset, record.meshInset}) {
        if (B3_IS_NULL(id)) continue;
        auto filter = B3_ID_EQUALS(id, record.exterior) ? exterior : b3Shape_GetFilter(id);
        if (refresh) {
            // The custom pair predicate may have changed even if the bit
            // masks did not. Force re-evaluation of existing broadphase pairs.
            auto invalidated = filter;
            invalidated.maskBits ^= refreshBit;
            b3Shape_SetFilter(id, invalidated, false);
        }
        b3Shape_SetFilter(id, filter, true);
    }
}

size_t World::addHull(const Mesh &source)
{
    if (source.points.size() < 4 || source.points.size() > INT32_MAX)
        throw std::invalid_argument("invalid convex point count");
    std::vector<b3Vec3> points;
    points.reserve(source.points.size());
    for (auto point : source.points) {
        checkVector(point);
        points.push_back(toBox(point));
    }
    // The convex envelope is defined by the points, independent of any
    // triangle winding. Keep the exact hull when Box3D can represent it.
    const int count = int(points.size());
    HullPtr hull(b3CreateHull(points.data(), count, B3_MAX_HULL_VERTICES), b3DestroyHull);
    // A triangulated polyhedron has at most 3V - 6 edges. Dense input
    // can hit the edge limit before exhausting the vertex budget.
    constexpr int budget = (B3_MAX_HULL_EDGES + 6) / 3;
    if (!hull && count > budget) hull.reset(b3CreateHull(points.data(), count, budget));
    if (!hull) throw std::invalid_argument("degenerate convex hull");
    impl->hulls.push_back(std::move(hull));
    return impl->hulls.size() - 1;
}

size_t World::addMesh(const Mesh &source)
{
    std::vector<b3Vec3> points;
    points.reserve(source.points.size());
    for (Vec3 v : source.points) {
        checkVector(v);
        points.push_back(toBox(v));
    }
    auto indices = source.indices;
    auto geometry = buildMesh(points, indices, source.flipNormals);
    return impl->meshes.insert(std::make_unique<MeshRecord>(MeshRecord{std::move(geometry)}));
}

std::vector<BodyId> World::addArea(const Area &area)
{
    std::vector<size_t> meshes;
    meshes.reserve(area.meshes.size());
    std::vector<BodyId> ids;
    ids.reserve(area.actors.size());
    try {
        for (const auto &mesh : area.meshes) meshes.push_back(addMesh(mesh));
        for (Actor actor : area.actors) {
            for (auto &shape : actor.shapes) {
                if (shape.kind != Kind::mesh) continue;
                if (shape.mesh >= meshes.size()) throw std::invalid_argument("unknown area mesh");
                shape.mesh = meshes[shape.mesh];
            }
            BodyOptions options;
            options.actorGroup = actor.actorGroup;
            options.actorFlags = actor.actorFlags;
            ids.push_back(createBody(actor, options));
        }
    } catch (...) {
        for (auto id : ids) removeBody(id);
        for (auto mesh : meshes) impl->releaseMesh(mesh);
        throw;
    }
    for (auto mesh : meshes) impl->releaseMesh(mesh);
    return ids;
}

BodyId World::createBody(const Actor &actor, const BodyOptions &options)
{
    checkVector(options.velocity);
    checkVector(options.angularVelocity);
    const auto pose = transform(actor.pose);
    const auto positive = [](float v) { return std::isfinite(v) && v >= 0; };
    if (!(options.density > 0 && std::isfinite(options.density)) || !positive(options.mass) ||
        !positive(options.linearDamping) || !positive(options.angularDamping) ||
        !std::isfinite(options.gravityScale) || !positive(options.friction) || !positive(options.restitution) ||
        (actor.shapes.empty() && options.type == BodyType::dynamic))
        throw std::invalid_argument("invalid body options");
    for (const auto &shape : actor.shapes) validate(shape, impl->meshes, impl->hulls.size(), options.type);

    auto owner = std::make_unique<BodyRecord>();
    auto *record = owner.get();
    record->actor = actor;
    record->options = options;
    record->actor.actorGroup = options.actorGroup;
    record->actor.actorFlags = options.actorFlags;
    record->baseShapes = actor.shapes.size();
    record->shapes.resize(actor.shapes.size());
    auto def = b3DefaultBodyDef();
    def.type = bodyType(options.type);
    def.position = pose.p;
    def.rotation = pose.q;
    def.linearVelocity = toBox(options.velocity);
    def.angularVelocity = toBox(options.angularVelocity);
    def.linearDamping = options.linearDamping;
    def.angularDamping = options.angularDamping;
    def.gravityScale = options.gravityScale;
    def.isAwake = !options.asleep;
    def.enableSleep = options.allowSleep;
    def.fixedRotation = options.fixedRotation;
    def.isEnabled = options.enabled;
    def.userData = record;
    const auto id = impl->bodies.insert(std::move(owner));
    record->body = b3CreateBody(impl->world, &def);
    if (B3_IS_NULL(record->body)) {
        impl->bodies.erase(id);
        throw std::runtime_error("Box3D body creation failed");
    }
    try {
        for (size_t i = 0; i < actor.shapes.size(); ++i) {
            const auto &s = record->actor.shapes[i];
            auto &part = record->shapes[i];
            part.creationOrder = impl->nextShapeOrder++;
            part.source = &s;
            part.info = {id, i, options.type, s.kind, actor.objectId, actor.roomId, actor.soundMaterial,
                         s.mask, s.group, s.flags, s.material, s.volume, s.emitter, s.hasUserData,
                         options.actorGroup, options.actorFlags};
            impl->attach(*record, part);
        }
        updateMass(*record);
        if (options.type != BodyType::fixed) setMoving(impl->moving, *record, true);
    } catch (...) {
        setMoving(impl->moving, *record, false);
        b3DestroyBody(record->body);
        for (auto &part : record->shapes) impl->detach(part, true);
        impl->bodies.erase(id);
        throw;
    }
    impl->shapeCount += actor.shapes.size();
    return id;
}

BodyId World::spawn(const Shape &shape, Vec3 position, Vec3 velocity)
{
    Actor actor;
    actor.pose.position = position;
    actor.shapes.push_back(shape);
    BodyOptions options;
    options.type = BodyType::dynamic;
    options.velocity = velocity;
    return createBody(actor, options);
}

void World::removeBody(BodyId id)
{
    auto &record = impl->get(id);
    std::vector<b3JointId> attached(b3Body_GetJointCount(record.body));
    const int count = b3Body_GetJoints(record.body, attached.data(), int(attached.size()));
    for (int i = 0; i < count; ++i)
        removeJoint(static_cast<JointRecord *>(b3Joint_GetUserData(attached[i]))->id);
    for (auto it = impl->ignored.begin(); it != impl->ignored.end();) {
        if (it->first == id || it->second == id) it = impl->ignored.erase(it);
        else ++it;
    }
    if (record.options.type != BodyType::fixed) setMoving(impl->moving, record, false);
    b3DestroyBody(record.body);
    for (auto &part : record.shapes) impl->detach(part, true);
    impl->shapeCount -= record.shapes.size();
    impl->bodies.erase(id);
}

size_t World::shapeCount() const { return impl->shapeCount; }
bool World::hasBody(BodyId id) const { return impl->bodies.find(id) != nullptr; }
const Actor &World::actor(BodyId id) const { return impl->get(id).actor; }
const ShapeInfo &World::shapeInfo(BodyId id, size_t shape) const { return impl->get(id).shapes.at(shape).info; }

BodyState World::state(BodyId id) const
{
    const auto &record = impl->get(id);
    const auto body = record.body;
    const auto pose = toGame(b3Body_GetTransform(body));
    return {pose.position, toGame(b3Body_GetLinearVelocity(body)), !b3Body_IsAwake(body), pose,
            toGame(b3Body_GetAngularVelocity(body)), b3Body_GetMass(body), record.options.type, b3Body_IsEnabled(body)};
}

void World::setPose(BodyId id, const Pose &pose)
{
    auto &record = impl->get(id);
    const auto xf = transform(pose);
    record.target.reset();
    b3Body_SetTransform(record.body, xf.p, xf.q);
    if (record.options.type != BodyType::fixed) b3Body_SetAwake(record.body, true);
    record.actor.pose = pose;
    record.posePending = true;
}

void World::setKinematicTarget(BodyId id, const Pose &pose)
{
    auto &record = impl->get(id);
    if (record.options.type != BodyType::kinematic) throw std::invalid_argument("expected kinematic body");
    record.target = transform(pose);
}

void World::setVelocity(BodyId id, Vec3 linear, Vec3 angular)
{
    checkVector(linear);
    checkVector(angular);
    auto &record = impl->get(id);
    record.target.reset();
    b3Body_SetLinearVelocity(record.body, toBox(linear));
    b3Body_SetAngularVelocity(record.body, toBox(angular));
}

void World::impulse(BodyId id, Vec3 amount, std::optional<Vec3> point)
{
    checkVector(amount);
    if (point) checkVector(*point);
    const auto body = impl->get(id).body;
    if (point) b3Body_ApplyLinearImpulse(body, toBox(amount), toBox(*point), true);
    else b3Body_ApplyLinearImpulseToCenter(body, toBox(amount), true);
}

void World::angularImpulse(BodyId id, Vec3 amount)
{
    checkVector(amount);
    b3Body_ApplyAngularImpulse(impl->get(id).body, toBox(amount), true);
}

void World::force(BodyId id, Vec3 amount, std::optional<Vec3> point)
{
    checkVector(amount);
    if (point) checkVector(*point);
    const auto body = impl->get(id).body;
    if (point) b3Body_ApplyForce(body, toBox(amount), toBox(*point), true);
    else b3Body_ApplyForceToCenter(body, toBox(amount), true);
}

void World::torque(BodyId id, Vec3 amount)
{
    checkVector(amount);
    b3Body_ApplyTorque(impl->get(id).body, toBox(amount), true);
}

void World::setAsleep(BodyId id, bool asleep) { b3Body_SetAwake(impl->get(id).body, !asleep); }

void World::setBodyType(BodyId id, BodyType type)
{
    auto &record = impl->get(id);
    const auto previous = record.options.type;
    if (previous == type) return;
    if (type == BodyType::dynamic && !record.baseShapes) throw std::invalid_argument("empty dynamic body");
    for (const auto &shape : record.actor.shapes) validate(shape, impl->meshes, impl->hulls.size(), type);
    b3Body_SetType(record.body, bodyType(type));
    record.target.reset();
    record.options.type = type;
    record.posePending = true;
    for (auto &part : record.shapes) {
        part.info.type = type;
        impl->refilter(record, part);
    }
    updateMass(record);
    if (type == BodyType::fixed || previous == BodyType::fixed)
        setMoving(impl->moving, record, type != BodyType::fixed);
}

void World::setEnabled(BodyId id, bool enabled)
{
    auto &record = impl->get(id);
    if (enabled) b3Body_Enable(record.body);
    else b3Body_Disable(record.body);
    record.options.enabled = enabled;
}

bool World::contains(BodyId id, size_t index, Vec3 point, float radius) const
{
    checkVector(point);
    if (radius < 0 || !std::isfinite(radius)) throw std::invalid_argument("invalid overlap radius");
    const auto &record = impl->get(id);
    const auto shape = record.shapes.at(index).exterior;
    const auto position = b3InvTransformPoint(b3Body_GetTransform(record.body), toBox(point));
    const b3ShapeProxy proxy{&position, 1, radius};
    switch (b3Shape_GetType(shape)) {
    case b3_hullShape:
        return b3OverlapHull(b3Shape_GetHull(shape), b3Transform_identity, &proxy);
    case b3_sphereShape: {
        const auto sphere = b3Shape_GetSphere(shape);
        return b3OverlapSphere(&sphere, b3Transform_identity, &proxy);
    }
    case b3_capsuleShape: {
        const auto capsule = b3Shape_GetCapsule(shape);
        return b3OverlapCapsule(&capsule, b3Transform_identity, &proxy);
    }
    case b3_meshShape: {
        const auto mesh = b3Shape_GetMesh(shape);
        return b3OverlapMesh(&mesh, b3Transform_identity, &proxy);
    }
    default: throw std::logic_error("unknown body geometry");
    }
}

void World::setTriggers(BodyId id, const std::vector<Shape> &triggers)
{
    auto &body = impl->get(id);
    auto &actor = body.actor;
    auto next = triggers;
    for (auto &shape : next) {
        validate(shape, impl->meshes, impl->hulls.size(), body.options.type);
        transform(shape.local);
        if (!(shape.flags & triggerFlags)) shape.flags |= triggerFlags;
    }

    // Public shape descriptors are contiguous. The solver's user data
    // lives in a deque so appending a trigger cannot move existing tags.
    actor.shapes.reserve(body.baseShapes + next.size());
    for (auto &part : body.shapes) part.source = &actor.shapes[part.info.shape];
    // An old sensor may be the last remaining user of an area mesh
    // also needed by its replacement.
    for (const auto &shape : next)
        if (shape.kind == Kind::mesh) ++impl->meshes.find(shape.mesh)->references;
    const auto unpin = [&] {
        for (const auto &shape : next)
            if (shape.kind == Kind::mesh) impl->releaseMesh(shape.mesh);
    };
    const auto clear = [&] {
        while (body.shapes.size() > body.baseShapes) {
            auto &part = body.shapes.back();
            impl->detach(part);
            body.shapes.pop_back();
            --impl->shapeCount;
        }
        actor.shapes.resize(body.baseShapes);
    };
    clear();
    try {
        for (const auto &s : next) {
            const auto index = actor.shapes.size();
            auto &part = body.shapes.emplace_back();
            part.creationOrder = impl->nextShapeOrder++;
            ++impl->shapeCount;
            actor.shapes.push_back(s);
            part.source = &actor.shapes.back();
            part.info = {id, index, body.options.type, s.kind, actor.objectId, actor.roomId, actor.soundMaterial,
                         s.mask, s.group, s.flags, s.material, s.volume, s.emitter, s.hasUserData,
                         actor.actorGroup, actor.actorFlags};
            impl->attach(body, part);
        }
    } catch (...) {
        clear();
        unpin();
        updateMass(body);
        throw;
    }
    unpin();
    updateMass(body);
}

void World::setShapeGeometry(BodyId id, size_t index, const Shape &geometry)
{
    auto &record = impl->get(id);
    auto &part = record.shapes.at(index);
    validate(geometry, impl->meshes, impl->hulls.size(), record.options.type);
    auto shape = *part.source;
    shape.kind = geometry.kind;
    shape.local = geometry.local;
    shape.extents = geometry.extents;
    shape.radius = geometry.radius;
    shape.height = geometry.height;
    shape.mesh = geometry.mesh;
    shape.skin = geometry.skin;
    impl->rebuild(record, part, shape);
}

void World::setShapeFilter(BodyId id, size_t index, uint32_t group, uint32_t mask, uint32_t flags)
{
    checkGroup(group);
    auto &record = impl->get(id);
    auto &part = record.shapes.at(index);
    auto &source = record.actor.shapes[index];
    const bool refresh = part.info.group != group || part.info.flags != flags;
    part.info.group = source.group = group;
    part.info.mask = source.mask = mask;
    part.info.flags = source.flags = flags;
    impl->refilter(record, part, refresh);
}

void World::setActorFilter(BodyId id, uint32_t group, uint32_t flags)
{
    auto &record = impl->get(id);
    record.actor.actorGroup = record.options.actorGroup = group;
    record.actor.actorFlags = record.options.actorFlags = flags;
    for (auto &part : record.shapes) {
        part.info.actorGroup = group;
        part.info.actorFlags = flags;
        impl->refilter(record, part, true);
    }
}

void World::setActorMetadata(BodyId id, int32_t object, int32_t room, int32_t sound)
{
    auto &record = impl->get(id);
    const bool ownerChanged = record.actor.objectId != object;
    record.actor.objectId = object;
    record.actor.roomId = room;
    record.actor.soundMaterial = sound;
    for (auto &part : record.shapes) {
        part.info.objectId = object;
        part.info.roomId = room;
        part.info.soundMaterial = sound;
        if (ownerChanged && !impl->selfTriggerEvents) updateTriggerGroup(part, false);
    }
}

void World::setShapeMetadata(BodyId id, size_t index, uint32_t material, float volume, bool emitter)
{
    auto &record = impl->get(id);
    auto &part = record.shapes.at(index);
    auto &source = record.actor.shapes[index];
    part.info.material = source.material = material;
    part.info.volume = source.volume = volume;
    part.info.emitter = source.emitter = emitter;
    for (auto surface : {part.exterior, part.inset, part.meshInset}) {
        if (B3_IS_NULL(surface)) continue;
        auto properties = b3Shape_GetSurfaceMaterial(surface);
        properties.userMaterialId = solverMaterial(source);
        b3Shape_SetSurfaceMaterial(surface, properties);
    }
}

void World::setGroupCollision(unsigned a, unsigned b, bool enabled)
{
    checkGroup(a);
    checkGroup(b);
    if (bool(impl->groups[a] & settings::groupBit(b)) == enabled) return;
    impl->groups[a] ^= settings::groupBit(b);
    if (a != b) impl->groups[b] ^= settings::groupBit(a);
    impl->bodies.each([&](BodyRecord &body) {
        for (auto &part : body.shapes)
            if (part.info.group == a || part.info.group == b) impl->refilter(body, part, true);
    });
}

void World::setSelfTriggerEvents(bool enabled)
{
    if (impl->selfTriggerEvents == enabled) return;
    impl->selfTriggerEvents = enabled;
    impl->bodies.each([&](BodyRecord &body) {
        for (auto &part : body.shapes) updateTriggerGroup(part, enabled);
    });
}

void World::setPairCollision(BodyId a, BodyId b, bool enabled)
{
    if (a == b) throw std::invalid_argument("self collision pair");
    auto &first = impl->get(a);
    auto &second = impl->get(b);
    const auto key = std::minmax(a, b);
    if (enabled ? !impl->ignored.erase(key) : !impl->ignored.insert(key).second) return;
    auto &body = first.shapes.size() < second.shapes.size() ? first : second;
    for (auto &part : body.shapes) impl->refilter(body, part, true);
}
} // namespace dao::collision
