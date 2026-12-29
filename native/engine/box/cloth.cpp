#include "PCH/PhysicsPCH.h"
#include "box/cloth.h"
#include "box/access.h"
#include "physics/cloth.h"
#include "GraphicsStructures/ClothDescription.h"
#include "Math/Sphere.h"
#include "Physics/ClothMeshPrototype.h"
#include "Physics/MemoryStream.h"
#include "Physics/MemoryStreamAdapters.h"
#include "Physics/MeshFootprint.h"
#include "Physics/PhysicsCloth.h"
#include "Physics/PhysicsManager.h"
#include "Physics/PhysicsObject.h"
#include "Physics/PhysicsScene.h"
#include <cmath>

namespace Physics {
namespace {
using namespace dao::collision;

// These are the serialized flag bits assembled by ModelHierarchyReader.
enum ClothFlag : unsigned {
    pressure = 0x1, frozen = 0x2, gravity = 0x20, bending = 0x40, damping = 0x100, tearable = 0x1000
};
enum AttachmentType : unsigned { collidingShapes = 1, namedShape = 2, vertex = 3 };
enum AttachmentFlag : unsigned { twoWay = 1, tearableAttachment = 2 };

struct Pin {
    BodyId body = noBody;
    size_t shape = 0;
    Vec3 local{};
    bool feedback = false;
};

Pose initialPose(ISimulatableNode &node)
{
    Math::Matrix4x4f m;
    node.GetWorldMatrix(&m);
    return {{m.m00, m.m10, m.m20}, {m.m01, m.m11, m.m21},
            {m.m02, m.m12, m.m22}, {m.m03, m.m13, m.m23}};
}
} // namespace

struct ClothBinding {
    Cloth cloth;
    std::vector<Pin> pins;
    float thickness, response, wakeTime;

    ClothBinding(Cloth &&instance, const GraphicsStructures::ClothDescription &desc)
        : cloth(std::move(instance)), pins(cloth.positions().size()), thickness(desc.thickness),
          response(desc.attachmentResponseCoefficient), wakeTime(desc.wakeUpCounter)
    {
    }

    void attach(World &world, ShapeRef ref, const GraphicsStructures::ClothAttachment &attachment)
    {
        if (!ref.Get()) return;
        const auto info = dao::campaign::shapeOf(ref);
        if (!world.hasBody(info.body)) return;
        const auto &shapes = world.actor(info.body).shapes;
        if (info.shape >= shapes.size()) return;
        const auto &shape = shapes[info.shape];
        const auto transform = dao::campaign::worldPose(world.state(info.body).pose, shape.local);
        auto bind = [&](size_t index, Vec3 local) {
            if (cloth.pin(index, Cloth::transform(transform, local)))
                pins[index] = {info.body, info.shape, local, bool(attachment.flags & twoWay)};
        };
        if (attachment.type == vertex) {
            const auto &v = attachment.localPos;
            const float inv = v.w != 0 ? 1.f / v.w : 1.f;
            bind(attachment.vertexId, {v.x * inv, v.y * inv, v.z * inv});
        } else {
            for (size_t i = 0; i < pins.size(); ++i) {
                const auto point = cloth.positions()[i];
                if (shape.kind == Kind::convex || shape.kind == Kind::mesh) {
                    if (world.contains(info.body, info.shape, point, .5f * thickness))
                        bind(i, Cloth::toLocal(transform, point));
                } else if (auto local = Cloth::overlap(shape, transform, point, thickness)) {
                    bind(i, *local);
                }
            }
        }
        world.setShapeFilter(info.body, info.shape, info.group, info.mask | 0x800000u, info.flags);
    }

    void advance(World &world, float dt, Vec3 sceneGravity, MeshFootprint &out)
    {
        if (cloth.frozen()) return;
        // Never retain the actor's pointers. Deferred release may remove a
        // support independently of the cloth and its render node.
        for (size_t i = 0; i < pins.size(); ++i) {
            auto &pin = pins[i];
            if (pin.body == noBody) continue;
            if (!world.hasBody(pin.body) || pin.shape >= world.actor(pin.body).shapes.size()) {
                pin = {};
                cloth.release(i);
                continue;
            }
            const auto &shape = world.actor(pin.body).shapes[pin.shape];
            const auto pose = dao::campaign::worldPose(world.state(pin.body).pose, shape.local);
            cloth.pin(i, Cloth::transform(pose, pin.local));
        }
        if (!cloth.step(dt, sceneGravity)) return;
        for (size_t i = 0; i < pins.size(); ++i) {
            const auto &pin = pins[i];
            if (!pin.feedback || world.state(pin.body).type != BodyType::dynamic) continue;
            const auto j = cloth.reactionImpulse(i);
            world.impulse(pin.body, {j.x * response, j.y * response, j.z * response}, cloth.positions()[i]);
        }
        cloth.write(out);
    }
};

PhysicsCloth::PhysicsCloth(GraphicsStructures::ClothDescription *desc, MeshFootprint *data,
                           PhysicsObject *object, ISimulatableNode *node)
    : description(desc), meshData(data), physicsObject(object), scene(object ? object->scene : nullptr),
      simulatableNode(node), binding(nullptr), collisionGroup(2)
{
}

PhysicsCloth::~PhysicsCloth()
{
    dao::campaign::detachCloth(*this);
    delete binding;
    FreeMeshData();
}

void PhysicsCloth::FreeMeshData()
{
    if (!meshData) return;
    // ObjectNodeCloth::CreateMeshData shares one allocation between the
    // interleaved position, normal and texture fields.
    delete[] static_cast<char *>(meshData->verticesPosBegin);
    delete meshData->numVerticesPtr;
    delete[] meshData->indicesBegin;
    delete meshData->numIndicesPtr;
    delete[] meshData->parentIndicesBegin;
    delete meshData->numParentIndicesPtr;
    delete meshData;
    meshData = nullptr;
}

void PhysicsCloth::GetMemoryFootprint(int *size, int *other)
{
    *size = sizeof(*this);
    *other = binding ? static_cast<int>(sizeof(*binding) + binding->cloth.memoryBytes() +
                                       binding->pins.capacity() * sizeof(Pin)) : 0;
}

bool PhysicsCloth::CreateClothMesh()
{
    if (binding || !description || !meshData || !simulatableNode || !scene ||
        !description->clothMeshStream || !description->clothMeshStream->buffer)
        return false;
    const auto &d = *description;
    // The supported PC meshes are open, unweighted fabrics. Inflatable
    // bodies and topology changes need their own constraints and outputs.
    if ((d.flags & (pressure | tearable)) || d.solverIterations <= 0 ||
        !std::isfinite(d.thickness) || d.thickness < 0) return false;
    for (const auto &a : d.attachments)
        if (a.flags & tearableAttachment) return false;
    ClothSettings settings;
    settings.gravity = (d.flags & gravity) != 0;
    settings.frozen = (d.flags & frozen) != 0;
    settings.stretch = d.stretchingStiffness;
    settings.bend = (d.flags & bending) ? d.bendingStiffness : 0;
    settings.damping = (d.flags & damping) ? d.dampingCoefficient : 0;
    settings.density = d.density;
    settings.iterations = static_cast<unsigned>(d.solverIterations);
    settings.wakeTime = d.wakeUpCounter;
    settings.sleepSpeed = d.sleepLinearVelocity;
    settings.acceleration = {d.externalAcceleration.x, d.externalAcceleration.y, d.externalAcceleration.z};
    const auto &stream = *d.clothMeshStream->buffer;
    auto cloth = Cloth::create(stream.buffer, stream.length, initialPose(*simulatableNode), settings);
    if (!cloth || !cloth->write(*meshData)) return false;
    binding = new ClothBinding(std::move(*cloth), d);
    return true;
}

bool PhysicsCloth::Create(int group)
{
    if (!CreateClothMesh()) return false;
    collisionGroup = group;
    scene->activeCloths.push_back(this);
    return true;
}

void PhysicsCloth::AttachToShapes()
{
    auto &world = dao::campaign::world(*scene);
    for (auto &a : description->attachments) {
        if (a.type == collidingShapes) {
            for (auto *actor : physicsObject->actors)
                for (auto shape : actor->shapes)
                    binding->attach(world, shape, a);
        } else if (a.type == namedShape || a.type == vertex) {
            binding->attach(world, physicsObject->FindShapeByName(&a.shapeName), a);
        }
    }
}

void PhysicsCloth::PutToSleep() { binding->cloth.sleep(); }
bool PhysicsCloth::IsDynamic() { return !binding->cloth.frozen(); }
void PhysicsCloth::SetStatic() { binding->cloth.setFrozen(true); }
void PhysicsCloth::ClearStatic() { binding->cloth.setFrozen(false); }
void PhysicsCloth::WakeUp() { binding->cloth.wake(binding->wakeTime); }

void PhysicsCloth::ApplyWind(float x, float y, float z, bool wake)
{
    // Update() publishes the new external acceleration after the completed
    // batch. The next step reads all three components together.
    binding->cloth.setAcceleration({x, y, z});
    if (wake) binding->cloth.wake(.4f);
}

void PhysicsCloth::GetBoundingSphere(Math::Sphere *out)
{
    const auto b = binding->cloth.bounds();
    out->Set(Math::Vector4f(b.center.x, b.center.y, b.center.z, 1.f), b.radius);
}

bool PhysicsManager::CookClothMesh(ClothMeshPrototype *s, MemoryStream *owner)
{
    if (!s || !owner || !owner->buffer || s->flags || s->vertexFlags || s->vertexMasses) return false;
    auto bytes = Cloth::cook({s->numVertices, s->numTriangles, s->points, s->triangles,
                              s->pointStrideBytes, s->triangleStrideBytes, s->weldingDistance});
    if (bytes.empty()) return false;
    owner->storeBuffer(bytes.data(), static_cast<unsigned>(bytes.size()));
    return true;
}

void ClothMeshPrototype::SetTearable(bool enabled)
{
    // The mesh flag and the runtime simulation flag use different bits.
    constexpr unsigned meshTearable = 1u << 8;
    if (enabled) flags |= meshTearable;
    else flags &= ~meshTearable;
}
} // namespace Physics

namespace dao::campaign {
void advanceCloth(Physics::PhysicsScene &scene, float dt, collision::Vec3 gravity)
{
    for (auto *owner : scene.activeCloths)
        owner->binding->advance(world(scene), dt, gravity, *owner->meshData);
}

void updateClothNodes(Physics::PhysicsScene &scene)
{
    for (auto *owner : scene.activeCloths)
        if (owner->simulatableNode)
            owner->simulatableNode->Update();
}

void detachCloth(Physics::PhysicsCloth &cloth)
{
    // Object::AttachToPhysicsScene can rebind the same node before the old
    // scene drains its release queue. A later deletion must leave it alone.
    if (cloth.scene) {
        auto &active = cloth.scene->activeCloths;
        active.erase(std::remove(active.begin(), active.end(), &cloth), active.end());
        cloth.scene = nullptr;
    }
    if (cloth.simulatableNode) {
        cloth.simulatableNode->ClearPhysicsActor();
        cloth.simulatableNode = nullptr;
    }
    cloth.physicsObject = nullptr;
}

void clearCloth(Physics::PhysicsScene &scene)
{
    while (!scene.activeCloths.empty()) {
        auto *owner = scene.activeCloths.back();
        if (owner->physicsObject) owner->physicsObject->cloths.RemoveValue(owner);
        delete owner;
    }
}
} // namespace dao::campaign
