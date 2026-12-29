#include "PCH/PhysicsPCH.h"
#include "box/transforms.h"
#include "physics/mesh.h"
#include "GraphicsStructures/PHYTypes.h"
#include "Math/MathEpsilon.h"
#include "Multithreading/ScopedLock.h"
#include "Physics/BoxShapePrototype.h"
#include "Physics/CapsuleShapePrototype.h"
#include "Physics/ConvexShapePrototype.h"
#include "Physics/ISimulatable.h"
#include "Physics/ISimulatableNode.h"
#include "Physics/MaterialPrototype.h"
#include "Physics/MemoryStream.h"
#include "Physics/MemoryStreamAdapters.h"
#include "Physics/MeshShapePrototype.h"
#include "Physics/PhysicsObject.h"
#include "Physics/PhysicsParticleActor.h"
#include "Physics/PhysicsScene.h"
#include "Physics/SphereShapePrototype.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace Physics {
using namespace dao::collision;
using dao::campaign::vector;
using dao::campaign::toPose;
using Multithreading::ScopedLock;

size_t PhysicsScene::meshIndex(const unsigned char *data, size_t length, bool convex)
{
    if (!data || !length) throw std::invalid_argument("Missing cooked geometry");
    // Shared model instances often load separate byte strings for the same
    // collision surface. A hash locates candidates, exact equality decides.
    const auto key = std::hash<std::string_view>{}({reinterpret_cast<const char *>(data), length});
    const auto range = geometry.equal_range(key);
    for (auto it = range.first; it != range.second; ++it) {
        const auto &entry = it->second;
        if (entry.convex == convex && entry.bytes.size() == length &&
            !std::memcmp(entry.bytes.data(), data, length)) return entry.index;
    }
    const auto mesh = decodeMesh(data, length, convex);
    const auto index = convex ? simulation.addHull(mesh) : simulation.addMesh(mesh);
    geometry.emplace(key, GeometryCache{{data, data + length}, index, convex});
    return index;
}

namespace {
std::optional<Shape> shapeFrom(PhysicsScene &scene, ShapePrototype &proto, int group, bool trigger)
{
    using namespace GraphicsStructures;
    Shape shape;
    switch (proto.kind) {
    case kSphereShape:
        shape.kind = Kind::sphere;
        shape.radius = static_cast<SphereShapePrototype &>(proto).radius;
        if (!(shape.radius > 0)) return {};
        break;
    case kBoxShape: {
        shape.kind = Kind::box;
        const auto &d = static_cast<BoxShapePrototype &>(proto).dimensions;
        shape.extents = {d.x, d.y, d.z};
        if (!(d.x > 0 && d.y > 0 && d.z > 0)) return {};
        break;
    }
    case kCapsuleShape:
        shape.kind = Kind::capsule;
        shape.height = static_cast<CapsuleShapePrototype &>(proto).height;
        shape.radius = static_cast<CapsuleShapePrototype &>(proto).radius;
        if (!(shape.radius > 0 && shape.height > 0)) return {};
        break;
    case kConvexShape:
    case kMeshShape: {
        const bool convex = proto.kind == kConvexShape;
        auto *stream = convex ? static_cast<ConvexShapePrototype &>(proto).GetMesh()
                              : static_cast<MeshShapePrototype &>(proto).GetMesh();
        if (!stream) throw std::invalid_argument("Mesh has no collision record");
        const auto bytes = stream->MakeReadStream();
        shape.kind = convex ? Kind::convex : Kind::mesh;
        shape.mesh = scene.meshIndex(bytes.data, bytes.length, convex);
        break;
    }
    default:
        throw std::invalid_argument("Unrecognized rigid shape");
    }
    shape.local = toPose(proto.GetLocalPose().m);
    shape.flags = trigger ? 7 : 0;
    shape.group = group == 3 || group == 5 || group == 8 ? unsigned(group) : proto.collisionGroup;
    shape.mask = proto.collisionMask;
    shape.material = proto.hasMaterialName ? scene.materialIndex(proto.materialName) : 0;
    shape.volume = proto.volume;
    shape.emitter = proto.allowEmitterSpawn;
    return shape;
}
} // namespace

bool PhysicsActor::build(RigidBodyPrototype &desc, const Pose &pose, BodyOptions options)
{
    name = desc.GetName();
    actorGroup = static_cast<int>(options.actorGroup);
    Actor record;
    record.pose = pose;
    auto *parent = node ? node->GetOwnerSimulatable() : nullptr;
    record.objectId = parent ? parent->GetActorObjectId() : 0;
    options.density = desc.density == 0 ? Math::EPSILON : desc.density;
    if (!desc.collisionResponseEnabled) options.actorFlags |= 2;

    shapeData.reserve(desc.shapes.size());
    record.shapes.reserve(desc.shapes.size());
    for (auto **it = desc.shapes.Begin(); it != desc.shapes.End(); ++it) {
        auto shape = shapeFrom(*scene, **it, actorGroup, forceStatic);
        if (!shape) continue;
        shapeData.push_back({scene, noBody, record.shapes.size(), (*it)->name8});
        record.shapes.push_back(*shape);
    }
    if (record.shapes.empty()) return false;
    if (auto *mat = scene->material(record.shapes.front().material)) {
        options.friction = mat->dynamicFriction;
        options.restitution = mat->restitution;
    }
    body = scene->simulation.createBody(record, options);
    scene->Register(body, {this, nullptr});
    for (auto &shape : shapeData) {
        shape.body = body;
        shapes.push_back(ShapeRef{&shape});
    }
    return true;
}

bool PhysicsActor::Create(RigidBodyPrototype *desc, ISimulatableNode *ownerNode, int group, bool makeStatic)
{
    if (!desc) return false;
    ScopedLock lock(&scene->mutex, true);
    forceStatic = makeStatic;
    bodyType = forceStatic ? 2 : desc->bodyType;
    node = ownerNode;
    for (auto **it = desc->joints.Begin(); it != desc->joints.End(); ++it) jointPrototypes.push_back(*it);
    for (auto **it = desc->linked.Begin(); it != desc->linked.End(); ++it) linkedObjectPrototypes.push_back(*it);
    BodyOptions options;
    options.type = IsStatic() ? BodyType::fixed : IsKinematic() ? BodyType::kinematic : BodyType::dynamic;
    options.actorGroup = group;
    try {
        Pose pose;
        pose.position = vector(&desc->position.x);
        if (node) {
            Math::Matrix4x4f m;
            node->GetWorldMatrix(&m);
            pose = toPose(m.m);
        }
        return build(*desc, pose, options);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Box3D collision actor failed (group %d, type %d): %s\n", group, bodyType, e.what());
        return false;
    }
}

bool PhysicsParticleActor::Create(const float *position, const float *velocity, float gravity,
                                  RigidBodyPrototype *desc, GraphicsStructures::PhysicsSpriteParticle *source, int group)
{
    if (!desc) return false;
    ScopedLock lock(&scene->mutex, true);
    owner = source;
    bodyType = desc->bodyType;
    Pose pose;
    pose.position = vector(position);
    BodyOptions options;
    options.actorGroup = group;
    options.type = BodyType::dynamic;
    options.gravityScale = gravity > 0 ? 1 : 0;
    options.velocity = vector(velocity);
    return build(*desc, pose, options);
}

void PhysicsParticleActor::SetSphereRadius(float radius)
{
    ScopedLock lock(&scene->mutex, true);
    if (!(radius > 0) || !scene->simulation.hasBody(body)) return;
    auto sphere = scene->simulation.actor(body).shapes.front();
    if (sphere.kind == Kind::sphere && sphere.radius != radius) {
        sphere.radius = radius;
        scene->simulation.setShapeGeometry(body, 0, sphere);
    }
}

void PhysicsActor::CreateTriggerShapes(float margin)
{
    ScopedLock lock(&scene->mutex, true);
    if (!scene->simulation.hasBody(body)) return;
    std::vector<Shape> sensors;
    for (const auto &ref : shapeData) {
        auto shape = scene->simulation.actor(body).shapes[ref.index];
        if (shape.kind != Kind::box) continue;
        shape.extents.x += margin;
        shape.extents.y += margin;
        shape.extents.z += margin;
        shape.group = 3;
        shape.flags |= 7;
        sensors.push_back(shape);
    }
    scene->simulation.setTriggers(body, sensors);
}
} // namespace Physics
