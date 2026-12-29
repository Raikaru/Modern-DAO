// Opt-in test of the game-facing interfaces. Build this translation unit
// with the same include paths, ABI and selected provider as dao_game.
#include "PCH/PhysicsPCH.h"
#include "EC/ITimer.h"
#include "GraphicsStructures/ClothDescription.h"
#include "Math/CollisionOutputParameter.h"
#include "Math/MathEpsilon.h"
#include "Math/Sphere.h"
#include "Multithreading/ThreadManager.h"
#include "Physics/BoxShapePrototype.h"
#include "Physics/ClothMeshPrototype.h"
#include "Physics/Contact.h"
#include "Physics/D6JointPrototype.h"
#include "Physics/IPhysicsController.h"
#include "Physics/IPhysicsJoint.h"
#include "Physics/IPhysicsTriggerReport.h"
#include "Physics/ISimulatable.h"
#include "Physics/ISimulatableNode.h"
#include "Physics/MaterialPrototype.h"
#include "Physics/MemoryStream.h"
#include "Physics/MeshFootprint.h"
#include "Physics/PhysicsCloth.h"
#include "Physics/PhysicsControllerHitReport.h"
#include "Physics/PhysicsManager.h"
#include "Physics/PhysicsObject.h"
#include "Physics/PhysicsScene.h"
#include "Physics/PhysicsWorld.h"
#include "Physics/SCtrlCapsuleDesc.h"
#include "Physics/TriggerEventObjImp.h"
#include "Port/PhysicsSettings.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>

namespace dao::bench {
namespace {
using namespace Physics;
using ECBase::ECString;
using Math::Matrix4x4f;
using Math::Vector4f;
enum BodyMode { dynamicBody, kinematicBody, staticBody };
constexpr int impulseMode = 1;

void check(bool condition, const char *failure)
{
    if (!condition) throw std::runtime_error(failure);
}

void close(float value, float expected, float tolerance, const char *failure)
{
    if (std::abs(value - expected) <= tolerance) return;
    std::fprintf(stderr, "%s expected %.6f got %.6f\n", failure, expected, value);
    throw std::runtime_error(failure);
}

struct Scene {
    std::unique_ptr<PhysicsWorld> world{PhysicsManager::Get()->CreateWorld()};
    IPhysicsScene *scene = world->CreateScene(true);
    ~Scene() { world->ReleaseScene(scene); }

    void step(int frames = 1)
    {
        for (int i = 0; i < frames; ++i) {
            world->BeginUpdate();
            // Replace the wall-clock sample with one full campaign tick.
            // UpdateScene still schedules the provider and fetches reports.
            PhysicsManager::Get()->GetTimer()->deltaSeconds = port::physics::maxStep;
            world->UpdateScene(scene);
        }
    }
};

// Supply only the model and transform callbacks normally implemented by
// the renderer. The physics manager, objects, actors and reports are real.
struct Node final : ISimulatableNode {
    ISimulatable *owner;
    RigidBodyPrototype body;
    Matrix4x4f pose = *Matrix4x4f::GetIdentity();
    PhysicsActor *actor = nullptr;
    unsigned updates = 0, clothUpdates = 0, clears = 0;

    explicit Node(ISimulatable *owner) : owner(owner) {}
    void GetWorldMatrix(Matrix4x4f *out) override { *out = pose; }
    PhysicsActor *GetPhysicsActor() override { return actor; }
    ISimulatable *GetOwnerSimulatable() override { return owner; }
    void ClearPhysicsActor() override { actor = nullptr; ++clears; }
    void Update() override { ++clothUpdates; }
    void MarkPhysicsMoved() override { ++updates; }
};

struct Model final : ISimulatable {
    std::vector<std::unique_ptr<Node>> nodes;
    std::unique_ptr<PhysicsObject> object;
    void *data = nullptr;
    unsigned id, mask = 0;

    explicit Model(unsigned id) : id(id) {}
    Graphics::IAnimatable *GetAnimatable() override { return nullptr; }
    void SetSimulatableUserData(void *p) override { data = p; }
    void *GetSimulatableUserData() override { return data; }
    void SetActorObjectId(unsigned value) override { id = value; }
    unsigned GetActorObjectId() override { return id; }
    void AddGroupsMaskBits(unsigned bits) override { mask |= bits; }
    unsigned GetGroupsMask() override { return mask; }
    void SetGroupsMask(unsigned value) override { mask = value; }
    unsigned GetPhysicsDescriptionNames(ECBase::ECDynArray<ECString> *names) override
    {
        for (auto &node : nodes) names->push_back(node->body.GetName());
        return names->size();
    }

    ISimulatableNode *FindSimulatableNodeByName(const ECString *name) override
    {
        for (auto &node : nodes)
            if (node->body.GetName() == *name) return node.get();
        return nullptr;
    }

    bool AttachToPhysicsScene(IPhysicsScene *scene) override
    {
        const Vector4f origin(0, 0, 0, 1);
        object.reset(scene->CreatePhysicsObject(&origin.x, this));
        if (!object) return false;
        for (auto &node : nodes) {
            node->actor = object->CreateActor(&node->body, node->body.GetName(), false);
            if (!node->actor || node->actor->GetSimulatableNode() != node.get()) return false;
        }
        object->CreateJoints();
        return true;
    }

    bool DetachFromPhysicsScene(IPhysicsScene *) override
    {
        object.reset();
        for (auto &node : nodes)
            if (node->actor) return false;
        return true;
    }

    Node &box(const wchar_t *name, BodyMode mode, unsigned group, unsigned layer, Vector3f center, Vector3f half)
    {
        auto &node = *nodes.emplace_back(std::make_unique<Node>(this));
        node.pose.m03 = center.x;
        node.pose.m13 = center.y;
        node.pose.m23 = center.z;
        node.body.name.Assign(name);
        node.body.bodyType = mode;
        node.body.density = 8;
        node.body.collisionGroup = group;
        auto *shape = new BoxShapePrototype(half);
        shape->name8.Assign(name);
        shape->collisionMask = layer;
        shape->collisionGroup = group;
        shape->volume = 8 * half.x * half.y * half.z;
        shape->allowEmitterSpawn = true;
        node.body.AddShape(shape);
        return node;
    }
};

void invalidGeometry()
{
    Scene test;
    Model model(39);
    auto &node = model.box(L"degenerate", dynamicBody, 1, 0x20, {0, 0, 2}, {0, .25f, .25f});
    check(!model.AttachToPhysicsScene(test.scene), "empty actor must fail to attach");
    check(!model.object->HasActorsOrCloths() && !node.actor, "rejected body not published");
    test.step();
    check(!node.updates, "no transform callback for a rejected body");
    check(model.DetachFromPhysicsScene(test.scene), "rejected actor cleanup");
    test.step();
}

void invalidCloth()
{
    Scene test;
    Model model(40);
    check(model.AttachToPhysicsScene(test.scene), "empty cloth owner");
    auto &node = model.box(L"cloth", dynamicBody, 1, 0x20, {0, 0, 2}, {.25f, .25f, .25f});
    // CreateCloth owns the supplied output even on failure. No invalid
    // instance may be published or added to the scene's update list.
    auto *output = new MeshFootprint;
    output->numVerticesPtr = new unsigned(0);
    check(!model.object->CreateCloth(nullptr, &node.body.name, output), "null cloth description accepted");
    check(!model.object->HasActorsOrCloths() && !model.object->cloths.size() && !node.actor,
          "failed cloth still registered");
    model.object->AttachCloths();
    // Rebind the same node before the next update. A deferred cleanup of
    // the failed cloth would clear this new owner.
    auto *actor = model.object->CreateActor(&node.body, node.body.GetName(), false);
    check(actor, "reuse node after failed cloth");
    node.actor = actor;
    test.step(2);
    check(node.actor == actor && node.updates, "failed cloth invalidated reused node");
    check(model.DetachFromPhysicsScene(test.scene), "invalid cloth cleanup");
    test.step();
}

void clothBinding()
{
    Scene test;
    Model model(50);
    check(model.AttachToPhysicsScene(test.scene), "cloth scene");
    auto &node = model.box(L"fabric", dynamicBody, 1, 0x20, {0, 0, 2}, {.25f, .25f, .25f});

    const float points[][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}};
    const unsigned indices[] = {0, 1, 2, 2, 1, 3};
    ClothMeshPrototype mesh;
    mesh.numVertices = 4;
    mesh.numTriangles = 2;
    mesh.pointStrideBytes = sizeof(points[0]);
    mesh.triangleStrideBytes = sizeof(indices[0]);
    mesh.points = points;
    mesh.triangles = indices;
    GraphicsStructures::ClothDescription desc;
    desc.clothMeshStream = new MemoryStream;
    check(PhysicsManager::Get()->CookClothMesh(&mesh, desc.clothMeshStream), "cook cloth");

    // Match ObjectNodeCloth's interleaved position and normal storage.
    auto create = [&](unsigned vertices, unsigned parentStride = 0) {
        auto *out = new MeshFootprint;
        const unsigned stride = 6 * sizeof(float);
        auto *data = new char[vertices * stride]();
        out->verticesPosBegin = data;
        out->verticesNormalBegin = data + 3 * sizeof(float);
        out->verticesPosByteStride = out->verticesNormalByteStride = stride;
        out->maxVertices = vertices;
        out->numVerticesPtr = new unsigned(0);
        out->maxIndices = 6;
        out->indicesBegin = new unsigned[6];
        out->indicesByteStride = sizeof(unsigned);
        out->numIndicesPtr = new unsigned(0);
        if (parentStride) {
            out->maxParentIndices = vertices;
            out->parentIndicesBegin = new unsigned[vertices];
            out->parentIndicesByteStride = parentStride;
            out->numParentIndicesPtr = new unsigned(0);
        }
        return model.object->CreateCloth(&desc, &node.body.name, out);
    };

    auto *first = create(4);
    check(first, "create cloth");
    check(!create(3), "cloth output too small");
    check(!create(4, sizeof(unsigned) - 1), "short parent index stride");
    check(!node.clears && model.object->cloths.size() == 1, "failed cloth disturbed live node");
    model.object->AttachCloths();
    test.step(2);
    check(node.clothUpdates && *first->meshData->numVerticesPtr == 4 &&
          *first->meshData->numIndicesPtr == 6, "cloth output");
    Math::Sphere bounds;
    first->GetBoundingSphere(&bounds);
    close(bounds.center.z, 2, .01f, "cloth world pose");

    // Reuse the node before the old scene entry is reclaimed.
    model.object->ReleaseCloth(first);
    check(node.clears == 1 && !model.object->HasActorsOrCloths(), "cloth release");
    const auto before = node.clothUpdates;
    auto *second = create(4);
    check(second, "rebind cloth");
    test.step(2);
    check(node.clears == 1 && node.clothUpdates > before && *second->meshData->numIndicesPtr == 6,
          "old cloth cleared the new binding");
    check(model.DetachFromPhysicsScene(test.scene) && node.clears == 2, "cloth teardown");
    const auto after = node.clothUpdates;
    test.step(2);
    check(node.clears == 2 && node.clothUpdates == after, "stale cloth callback");
}

void actorBinding()
{
    Scene test;
    Model model(41);
    auto &node = model.box(L"probe", kinematicBody, 1, 0x20, {0, 0, 3}, {.25f, .25f, .25f});
    check(model.AttachToPhysicsScene(test.scene), "attach model");
    auto *actor = node.actor;
    check(actor->IsKinematic() && actor->GetActorGroup() == 1, "initial kinematic state");
    auto shape = actor->FindShapeByName(&node.body.name);
    check(shape.Get() && shape.AllowsEmitterSpawn(), "shape metadata");
    close(shape.Volume(), .125f, .0001f, "shape volume");
    test.step();
    const auto initial = actor->GetGlobalPose();
    close(initial.m23, 3, .001f, "initial node transform");
    const Vector4f start(0, 0, 5, 1), end(0, 0, 1, 1);
    RaycastResult hit;
    // A model-owned actor reads room and material from the render model
    // when present. A model without graphics uses the game defaults.
    actor->SetRoomId(23);
    check(test.scene->RaycastClosestSegment(&hit, &start.x, &end.x, 0x20, false), "actor ray");
    check(hit.objectId == 41 && hit.physicsActor == actor && hit.ownerSimulatable == &model &&
          hit.collisionMask == 0x20, "actor ray metadata");
    close(hit.point.z, 3.25f, .001f, "actor ray height");
    std::fprintf(stderr, "binding actor id=%d room=%d sound=%d mask=%#x\n",
                 hit.objectId, hit.roomId, hit.soundMaterial, hit.collisionMask);
    check(hit.roomId == -1 && hit.soundMaterial == 0, "model metadata defaults");
    actor->SetGroupsMask(0x40);
    check(!test.scene->RaycastClosestSegment(&hit, &start.x, &end.x, 0x20, false), "removed layer");
    check(test.scene->RaycastClosestSegment(&hit, &start.x, &end.x, 0x40, false), "new layer");
    node.pose.m03 = 1;
    actor->SetGlobalPose(node.pose.m);
    test.step(2);
    close(actor->GetGlobalPose().m03, 1, .001f, "kinematic target");
    model.object->SetDynamic();
    check(actor->IsDynamic(), "dynamic transition");
    const Vector4f impulse(2, 0, 0, 0);
    actor->AddForce(&impulse.x, impulseMode);
    test.step(6);
    const auto pose = actor->GetGlobalPose();
    std::fprintf(stderr, "binding impulse x=%.5f z=%.5f updates=%u\n", pose.m03, pose.m23, node.updates);
    close(pose.m03, 1 + 12 * port::physics::maxStep, .01f, "impulse response");
    check(pose.m23 < 3 && node.updates, "simulation updates dynamic node");
    check(model.DetachFromPhysicsScene(test.scene), "node cleared on teardown");
    test.step();
    const Vector4f oldStart(pose.m03, 0, 5, 1), oldEnd(pose.m03, 0, 1, 1);
    check(!test.scene->RaycastClosestSegment(&hit, &oldStart.x, &oldEnd.x, 0x40, false),
          "released actor absent from scene");
}

void ragdoll()
{
    Scene test;
    Model model(42);
    auto &torso = model.box(L"torso", dynamicBody, 1, 0x20, {0, 0, 4}, {.2f, .2f, .4f});
    auto &arm = model.box(L"arm", dynamicBody, 1, 0x20, {0, 0, 3}, {.2f, .2f, .4f});
    auto *joint = new D6JointPrototype(arm.body.GetName());
    joint->collisionEnabled = false;
    joint->localAnchorA.z = -.5f;
    joint->localAnchorB.z = .5f;
    joint->xMotion = joint->yMotion = joint->zMotion = 0;
    joint->swing1Motion = joint->swing2Motion = joint->twistMotion = 1;
    joint->linearLimit = {};
    joint->swing1Limit = joint->swing2Limit = {.45f, 0, 0, 0};
    joint->twistLow = {-.35f, 0, 0, 0};
    joint->twistHigh = {.35f, 0, 0, 0};
    torso.body.AddJoint(joint);
    check(model.AttachToPhysicsScene(test.scene), "ragdoll attach");
    ECBase::ECDynArray<IPhysicsJoint *> attached(0);
    torso.actor->GetJointsWithActor(arm.actor, attached);
    check(attached.size() == 1, "joint discovery by node name");
    IPhysicsActor *a = nullptr, *b = nullptr;
    attached[0]->GetActors(&a, &b);
    check(a == torso.actor && b == arm.actor, "joint endpoints");

    model.object->SetKinematic();
    check(a->IsKinematic() && b->IsKinematic(), "animation controls both bodies");
    for (auto &node : model.nodes) {
        node->pose.m03 = 2;
        node->actor->SetGlobalPose(node->pose.m);
    }
    test.step(2);
    close(a->GetGlobalPose().m03, 2, .001f, "animated torso");
    close(b->GetGlobalPose().m03, 2, .001f, "animated limb");
    model.object->SetDynamic();
    check(a->IsDynamic() && b->IsDynamic(), "ragdoll activation");
    const Vector4f impulse(1, 0, 0, 0);
    b->AddForce(&impulse.x, impulseMode);
    test.step(12);
    const Matrix4x4f parent = a->GetGlobalPose(), child = b->GetGlobalPose();
    const float dx = parent.m03 - child.m03 - .5f * (parent.m02 + child.m02);
    const float dy = parent.m13 - child.m13 - .5f * (parent.m12 + child.m12);
    const float dz = parent.m23 - child.m23 - .5f * (parent.m22 + child.m22);
    const float separation = std::sqrt(dx*dx + dy*dy + dz*dz);
    std::fprintf(stderr, "binding ragdoll torso_x=%.5f arm_x=%.5f anchor_error=%.6f\n",
                 parent.m03, child.m03, separation);
    check(parent.m03 > 2.01f && child.m03 > 2.02f, "limb impulse reaches torso");
    check(parent.m23 < 3.7f && child.m23 < 2.7f && torso.updates && arm.updates, "falling ragdoll");
    check(separation < .04f, "ragdoll anchor separation");
    model.object->SetKinematic();
    test.step(2);
    check(a->IsKinematic() && b->IsKinematic(), "return to animation");
    check(model.DetachFromPhysicsScene(test.scene), "ragdoll nodes cleared on teardown");
    test.step();
}

void contacts()
{
    Scene test;
    Model model(43);
    auto &floor = model.box(L"ground", staticBody, 5, 0x20, {0, 0, -.5f}, {4, 4, .5f});
    auto &solid = model.box(L"solid", dynamicBody, 6, 0x40, {-1, 0, 1}, {.25f, .25f, .25f});
    auto &ghost = model.box(L"ghost", dynamicBody, 6, 0x40, {1, 0, 1}, {.25f, .25f, .25f});
    ghost.body.collisionResponseEnabled = false;
    check(model.AttachToPhysicsScene(test.scene), "contact actors");
    check(floor.actor->IsStatic(), "floor is static");
    unsigned reports = 0;
    for (int i = 0; i < 30; ++i) {
        test.step();
        ECBase::ECDynArray<Contact> events(0);
        test.scene->GetContacts(solid.actor, &events);
        for (auto it = events.Begin(); it != events.End(); ++it) {
            check((it->ownerA == solid.actor && it->ownerB == floor.actor) ||
                  (it->ownerB == solid.actor && it->ownerA == floor.actor), "contact owner filter");
            check(std::abs(it->normal[2]) > .95f, "ground normal");
            ++reports;
        }
    }
    const float supported = solid.actor->GetGlobalPose().m23;
    const float free = ghost.actor->GetGlobalPose().m23;
    std::fprintf(stderr, "binding contacts count=%u solid_z=%.5f response_off_z=%.5f\n",
                 reports, supported, free);
    check(reports && supported > .1f && free < -1, "contact reporting and response switch");
    check(model.DetachFromPhysicsScene(test.scene), "contact teardown");
    test.step();
}

void materials()
{
    MaterialPrototype low, high;
    low.name.Assign(L"low_bounce");
    high.name.Assign(L"high_bounce");
    low.restitution = .2f;
    high.restitution = .8f;
    low.dynamicFriction = high.dynamicFriction = low.staticFriction = high.staticFriction = .5f;
    Scene test;
    const auto first = test.scene->CreateMaterial(&low);
    const auto second = test.scene->CreateMaterial(&high);
    check(first && second && first != second, "distinct material registrations");
    test.scene->ReleaseMaterial(&low.name);
    // Sprite emitters create and then release both the registration and
    // its prototype. A still-live higher slot must retain its identity.
    for (int i = 0; i < 32; ++i) {
        auto *temporary = new MaterialPrototype;
        temporary->name = low.name;
        const auto id = test.scene->CreateMaterial(temporary);
        test.scene->ReleaseMaterialAndPrototype(&low.name);
        check(id == first, "released material slot reused");
    }
    check(test.scene->CreateMaterial(&low) == first, "material registration after emitter releases");

    Model model(46);
    auto &floor = model.box(L"floor", staticBody, 5, 0x20, {0, 0, -.5f}, {.75f, .75f, .5f});
    auto *left = floor.body.shapes[0];
    auto *right = left->Clone();
    floor.body.AddShape(right);
    left->position.x = -1;
    right->position.x = 1;
    right->name8.Assign(L"other");
    right->volume = left->volume;
    right->allowEmitterSpawn = left->allowEmitterSpawn;
    left->hasMaterialName = right->hasMaterialName = true;
    left->materialName = low.name;
    right->materialName = high.name;
    auto &a = model.box(L"low", dynamicBody, 6, 0x40, {-1, 0, 2}, {.25f, .25f, .25f});
    auto &b = model.box(L"high", dynamicBody, 6, 0x40, {1, 0, 2}, {.25f, .25f, .25f});
    check(model.AttachToPhysicsScene(test.scene), "material fixture attach");
    test.step(18);
    float peakA = 0, peakB = 0;
    for (int i = 0; i < 22; ++i) {
        test.step();
        peakA = std::max(peakA, a.actor->GetGlobalPose().m23);
        peakB = std::max(peakB, b.actor->GetGlobalPose().m23);
    }
    std::fprintf(stderr, "binding materials rebound heights %.5f and %.5f\n", peakA, peakB);
    close(peakA, .416f, .005f, "first material rebound");
    close(peakB, 1.037f, .005f, "second material rebound");
    check(model.DetachFromPhysicsScene(test.scene), "material fixture teardown");
    test.step();
    test.scene->ReleaseMaterial(&low.name);
    test.scene->ReleaseMaterial(&high.name);
}

struct Reports final : IPhysicsTriggerReport, IControllerHitHandler {
    unsigned phases = 0, wallHits = 0, controllerHits = 0;
    IPhysicsController *other = nullptr;

    void OnTrigger(TriggerEventObjImp *a, unsigned maskA, TriggerEventObjImp *b, unsigned maskB,
                   unsigned phase) override
    {
        a->ReadShape();
        b->ReadShape();
        if (a->actorGroup == 5 && b->actorGroup == 4 && maskA == 0x20 && maskB == 0x10 &&
            unsigned(a->groupsMaskBits0) == maskA && unsigned(b->groupsMaskBits0) == maskB)
            phases |= phase;
    }

    int onShapeHit(ControllerShapeHit *hit) override
    {
        if (hit->controller && hit->worldNormal.x < -.9f) ++wallHits;
        return 0;
    }
    int onControllerHit(ControllersHit *hit) override
    {
        if (hit->controller && hit->other == other) ++controllerHits;
        return 0;
    }
};

struct PlaceableReports final : IPhysicsTriggerReport {
    unsigned padding = 0, traps = 0, stays = 0;
    float velocity = 0, idle = 0;

    void OnTrigger(TriggerEventObjImp *a, unsigned maskA, TriggerEventObjImp *b, unsigned maskB,
                   unsigned phase) override
    {
        // The campaign routes these two directions to different game events.
        a->ReadShape();
        b->ReadShape();
        if (a->actorGroup == 8 && b->actorGroup == 4 && maskA == 4 && maskB == 0x10 && (phase & 1))
            ++padding;
        if (a->actorGroup != 4 || b->actorGroup != 8 || maskA != 0x10 || maskB != 4) return;
        if (phase & 1) {
            ++traps;
            velocity = b->linearVelocity.x;
        }
        if (phase & 2) {
            ++stays;
            idle = b->linearVelocity.x;
        }
    }
};

void placeableTriggers(bool controllerFirst)
{
    PlaceableReports reports;
    Scene test;
    Model model(45);
    auto &door = model.box(L"door", kinematicBody, 8, 4, {1.5f, 0, 0}, {.25f, .5f, .5f});
    test.scene->SetTriggerReport(&reports);
    auto attachDoor = [&] {
        check(model.AttachToPhysicsScene(test.scene), "placeable attach");
        door.actor->CreateTriggerShapes(.2f);
    };
    if (!controllerFirst) attachDoor();
    SCtrlCapsuleDesc desc;
    desc.position = Vector4f(0, 0, 0, 1);
    desc.height = 1;
    desc.radius = .25f;
    desc.upAxis = 2;
    desc.slope = .5f;
    desc.skin = port::physics::controllerSkin;
    desc.step = .3f;
    auto *actor = test.scene->CreateController(&desc);
    check(actor, "placeable controller");
    actor->SetTrigger(true);
    actor->SetActorGroup(4);
    actor->SetShapesGroup(4);
    actor->SetGroupsMask(0x10);
    if (controllerFirst) attachDoor();
    test.step(2);

    // The SDK reports the completed motion on the following tick. Allow
    // both providers to deliver each phase before checking the event data.
    door.pose.m03 = .6f;
    door.actor->SetGlobalPose(door.pose.m);
    test.step(2);
    check(reports.padding == 1 && !reports.traps, "padding does not fire a trap");
    door.pose.m03 = .35f;
    door.actor->SetGlobalPose(door.pose.m);
    test.step(3);
    std::fprintf(stderr, "binding placeable controller_first=%d padding=%u traps=%u vx=%.5f idle=%.5f\n",
                 controllerFirst, reports.padding, reports.traps, reports.velocity, reports.idle);
    check(reports.padding == 1 && reports.traps == 1 && reports.stays, "single trap crossing and stay");
    close(reports.velocity, -.25f / port::physics::maxStep, .001f, "trap velocity on entry");
    close(reports.idle, 0, .001f, "trap velocity after motion");
    actor->QueueRelease();
    test.scene->SetTriggerReport(nullptr);
    check(model.DetachFromPhysicsScene(test.scene), "placeable teardown");
    test.step();
}

void controller()
{
    Reports reports;
    Scene test;
    Model model(44);
    model.box(L"floor", staticBody, 5, 0x20, {0, 0, -.5f}, {5, 5, .5f});
    auto &wall = model.box(L"wall", staticBody, 5, 0x20, {2, 0, 1}, {.2f, 2, 1});
    check(model.AttachToPhysicsScene(test.scene), "controller scenery");
    wall.actor->CreateTriggerShapes(1);
    test.scene->SetTriggerReport(&reports);
    SCtrlCapsuleDesc desc;
    desc.position = Vector4f(0, 0, 1.2f, 1);
    desc.height = 1;
    desc.radius = .3f;
    desc.upAxis = 2;
    desc.slope = .5f;
    desc.skin = port::physics::controllerSkin;
    desc.step = .3f;
    auto *actor = test.scene->CreateController(&desc);
    check(actor, "create capsule controller");
    actor->SetUserObject(&reports);
    actor->SetTrigger(true);
    actor->SetActorGroup(4);
    actor->SetShapesGroup(4);
    actor->SetGroupsMask(0x10);
    test.step();
    check(!reports.phases, "distant trigger remains inactive");
    const unsigned mask = 0x20;
    unsigned flags = 0;
    actor->Move(Vector4f(3, 0, -1, 0), 1u << 5, port::physics::minMove, flags, 1, &mask);
    test.step(3);
    const auto position = actor->GetDebugPosition();
    std::fprintf(stderr, "binding controller x=%.5f z=%.5f flags=%u wall_hits=%u phases=%u\n",
                 position.x, position.z, flags, reports.wallHits, reports.phases);
    check((flags & 5) == 5 && actor->IsCollidingSides() && actor->IsCollidingDown(), "wall and floor flags");
    close(position.x, 1.4f, .03f, "capsule stops before wall");
    close(position.z, .9f, .03f, "capsule rests on floor");
    check(reports.wallHits && (reports.phases & 3) == 3, "controller hit and trigger enter and stay");
    check(actor->SetPosition(&desc.position.x), "reset controller position");
    test.step(2);
    check(reports.phases == 7, "trigger leave");
    actor->SetShapesGroup(2);
    reports.phases = 0;
    const Vector4f inside(1.3f, 0, 1, 1);
    check(actor->SetPosition(&inside.x), "enter with collision group disabled");
    test.step(2);
    check(!reports.phases, "group prevents trigger callback");
    actor->SetShapesGroup(4);
    check(actor->SetPosition(&desc.position.x), "prepare controller pair");
    desc.position.x = -2;
    auto *other = test.scene->CreateController(&desc);
    check(other, "create second controller");
    reports.other = other;
    other->SetActorGroup(4);
    other->SetShapesGroup(4);
    other->SetGroupsMask(0x10);
    other->SetInteraction(0);
    test.step();
    const unsigned creature = 0x10;
    actor->Move(Vector4f(-3, 0, 0, 0), 1u << 4, port::physics::minMove, flags, 1, &creature);
    test.step();
    const auto stop = actor->GetDebugPosition();
    std::fprintf(stderr, "binding controller pair x=%.5f flags=%u hits=%u\n",
                 stop.x, flags, reports.controllerHits);
    check((flags & 1) && reports.controllerHits, "controller pair interaction");
    close(stop.x, desc.position.x + 2 * desc.radius + desc.skin, .03f, "capsule pair clearance");
    other->SetInteraction(1);
    check(other->GetInteraction() == 1, "disable controller pair interaction");
    actor->Move(Vector4f(-2, 0, 0, 0), 1u << 4, port::physics::minMove, flags, 1, &creature);
    test.step();
    close(actor->GetDebugPosition().x, stop.x - 2, .01f, "pass ignored controller");
    other->QueueRelease();
    actor->QueueRelease();
    test.scene->SetTriggerReport(nullptr);
    check(model.DetachFromPhysicsScene(test.scene), "controller scenery teardown");
    test.step();
}

// Exercise identical movement requests against real campaign objects. Keep
// endpoint checks here so either provider can run without a comparison build.
struct Walker final : IControllerHitHandler {
    IPhysicsController *actor = nullptr, *peer = nullptr;
    bool wall = false, ground = false, valid = true;

    Walker(Scene &test, float x, float y)
    {
        const auto capsule = port::physics::creatureCapsule(1.6f, .35f, true);
        SCtrlCapsuleDesc desc;
        desc.position = Vector4f(x, y, capsule.centerAboveFeet, 1);
        desc.radius = capsule.radius;
        desc.height = capsule.height;
        desc.upAxis = 2;
        desc.slope = float(std::cos(port::physics::slopeAngle)) + Math::EPSILON;
        desc.skin = port::physics::controllerSkin;
        desc.step = port::physics::stepOffset;
        actor = test.scene->CreateController(&desc);
        check(actor, "create moving character");
        actor->SetTrigger(true);
        actor->SetActorGroup(4);
        actor->SetShapesGroup(4);
        actor->SetGroupsMask(0x10);
        actor->SetInteraction(0);
        actor->SetUserObject(this);
    }

    void release()
    {
        if (!actor) return;
        actor->SetUserObject(nullptr);
        actor->QueueRelease();
        actor = nullptr;
    }
    ~Walker() override { release(); }

    int onControllerHit(ControllersHit *hit) override
    {
        valid &= hit->controller == actor && hit->other && hit->other != actor && (!peer || peer == hit->other);
        peer = hit->other;
        return 0;
    }
    int onShapeHit(ControllerShapeHit *hit) override
    {
        valid &= hit->controller == actor;
        // An inclined face can supply both lateral and downward contacts.
        wall |= std::abs(hit->dir.x) > .99f && hit->dir.x * hit->worldNormal.x < 0;
        ground |= hit->dir.z < -.99f && hit->worldNormal.z > 0;
        return 0;
    }

    // Reposition only the mover. Other controllers retain the pose reached
    // by their own movement, including in the same simulation tick.
    void walk(const char *name, Vector3f from, float dx, Vector3f target, unsigned expected,
              IPhysicsController *blocker = nullptr, bool retry = false)
    {
        check(actor->SetPosition(&from.x), "place moving character");
        const auto mask = port::physics::movementMask;
        const Vector4f displacement(dx, 0, port::physics::downMove, 0);
        unsigned flags = 0;
        auto move = [&] {
            peer = nullptr;
            wall = ground = false;
            actor->Move(displacement, mask, port::physics::minMove, flags, 1, &mask);
        };
        move();
        const bool ceiling = actor->IsCollidingUp();
        if (ceiling) {
            // Match CCCreature's separate retry under a low ceiling.
            check(actor->SetPosition(&from.x), "reset character under ceiling");
            actor->SetStepOffset(0);
            move();
            actor->SetStepOffset(port::physics::stepOffset);
        }
        const auto end = actor->GetDebugPosition();
        std::fprintf(stderr, "binding walk %s %.9g %.9g %.9g %.9g %.9g %.9g %.9g %u %d %d %d %d\n",
                     name, from.x, from.y, from.z, dx, end.x, end.y, end.z, flags,
                     int(ceiling), int(peer != nullptr), int(wall), int(ground));
        check(valid, "character callback owner");
        check(flags == expected && ceiling == retry, "character movement flags");
        check(actor->IsCollidingDown() && ground && actor->IsCollidingSides() == bool(flags & 1),
              "character ground and side contacts");
        check(peer == blocker && wall == (!blocker && (flags & 1)), "character obstacle identity");
        close(end.x, target.x, .001f, "character horizontal endpoint");
        close(end.y, target.y, .001f, "character lateral endpoint");
        close(end.z, target.z, .001f, "character standing height");
    }
};

void movingCharacters()
{
    Scene test;
    Model model(47);
    model.box(L"floor", staticBody, 5, 0x20, {0, 0, -.5f}, {8, 4, .5f});
    check(model.AttachToPhysicsScene(test.scene), "character floor");
    Walker mover(test, 0, 0), other(test, 2, 0);
    test.step();
    const Vector3f start(0, 0, .8f);
    // Two .21 radii plus the moving character's .10 clearance.
    constexpr float separation = .52f;
    mover.walk("stationary", start, 3, {2 - separation, 0, .8f}, 5, other.actor);
    // Off-center contact at a 3:4:5 normal projects the remaining motion
    // along the other capsule's tangent instead of stopping outright.
    const float y = .42f * .6f;
    const float stop = 2 - .42f * .8f - .1f;
    const float remaining = 2.25f - stop;
    mover.walk("glancing", {0, y, .8f}, 2.25f,
               {stop + .36f * remaining, y + .48f * remaining, .8f}, 5, other.actor);
    // INCLUDE is independent of the backing actor's shape mask and its
    // physical collision switch. The character itself remains interactive.
    other.actor->SetGroupsMask(0x40);
    mover.walk("excluded_mask", start, 3, {2 - separation, 0, .8f}, 5, other.actor);
    other.actor->SetGroupsMask(0x10);
    other.actor->SetCollisionEnabled(false);
    mover.walk("disabled_actor", start, 3, {2 - separation, 0, .8f}, 5, other.actor);
    other.actor->SetCollisionEnabled(true);
    check(mover.actor->SetPosition(&start.x), "restore moving pair");
    other.walk("approach", {2, 0, .8f}, -.5f, {1.5f, 0, .8f}, 4);
    mover.walk("approaching", start, 3, {1.5f - separation, 0, .8f}, 5, other.actor);
    test.step();
    mover.walk("advance", start, .75f, {.75f, 0, .8f}, 4);
    other.walk("opposing", {1.5f, 0, .8f}, -1, {.75f + separation, 0, .8f}, 5, mover.actor);
    test.step();
    // The target's interaction controls the result, independently of the
    // moving actor's own interaction. Mode 2 uses its shape group.
    mover.actor->SetInteraction(1);
    other.actor->SetInteraction(2);
    mover.walk("filtered_in", start, 2, {.75f, 0, .8f}, 5, other.actor);
    other.actor->SetShapesGroup(6);
    mover.walk("filtered_out", start, 2, {2, 0, .8f}, 4);
    other.actor->SetShapesGroup(4);
    other.actor->SetInteraction(1);
    Walker further(test, 3, 0);
    test.step();
    mover.walk("second_blocker", start, 4, {3 - separation, 0, .8f}, 5, further.actor);
    further.release();
    test.step(2);
    mover.walk("released", start, 4, {4, 0, .8f}, 4);
    mover.release();
    other.release();
    check(model.DetachFromPhysicsScene(test.scene), "character floor teardown");
    test.step();
}

void movingObstacles()
{
    Scene test;
    Model model(48);
    model.box(L"ground", staticBody, 5, 0x20, {0, 0, -.5f}, {8, 8, .5f});
    auto &crate = model.box(L"crate", dynamicBody, 5, 0x20, {2, 0, 1.25f}, {.25f, .5f, 1});
    auto &lift = model.box(L"lift", kinematicBody, 5, 0x20, {0, 4, .25f}, {1, 1, .25f});
    check(model.AttachToPhysicsScene(test.scene), "moving obstacles");
    Walker actor(test, 0, 0);
    test.step();
    check(crate.actor->IsDynamic() && lift.actor->IsKinematic(), "live obstacle modes");
    const Vector3f start(0, 0, .8f);
    constexpr float clearance = .25f + .21f + .1f;
    actor.walk("crate", start, 3, {2 - clearance, 0, .8f}, 5);
    // Unit volume at density 8. A 12-unit impulse advances it by .05/tick.
    const Vector4f impulse(12, 0, 0, 0);
    crate.actor->AddForce(&impulse.x, impulseMode);
    test.step(3);
    close(crate.actor->GetGlobalPose().m03, 2.15f, .001f, "moving crate");
    actor.walk("moving_crate", start, 3, {2.15f - clearance, 0, .8f}, 5);
    crate.actor->SetGroupsMask(0x40);
    actor.walk("ignored_crate", start, 3, {3, 0, .8f}, 4);

    actor.walk("lift", {0, 4, 1.6f}, 0, {0, 4, 1.3f}, 4);
    lift.pose.m23 += .06f;
    lift.actor->SetGlobalPose(lift.pose.m);
    test.step(2);
    actor.walk("lift_raised", {0, 4, 1.3f}, .1f, {.1f, 4, 1.36f}, 4);
    lift.pose.m03 = 3;
    lift.actor->SetGlobalPose(lift.pose.m);
    test.step(2);
    actor.walk("lift_removed", {.1f, 4, 1.36f}, 0, {.1f, 4, .8f}, 4);
    actor.release();
    check(model.DetachFromPhysicsScene(test.scene), "moving obstacle teardown");
    test.step();
}

void characterTerrain()
{
    Scene test;
    Model model(49);
    model.box(L"ground", staticBody, 5, 0x20, {0, 0, -.5f}, {8, 8, .5f});
    model.box(L"first", staticBody, 5, 0x20, {1, 0, .125f}, {.5f, 1, .125f});
    model.box(L"second", staticBody, 5, 0x20, {2, 0, .25f}, {.5f, 1, .25f});
    model.box(L"high", staticBody, 5, 0x20, {3.25f, 0, .75f}, {.75f, 1, .75f});
    model.box(L"lintel", staticBody, 5, 0x20, {0, -3, 1.95f}, {1, 1, .25f});
    const float c = 1 / std::sqrt(1.25f), s = c / 2;
    auto &ramp = model.box(L"ramp", staticBody, 5, 0x20, {0, 4, .25f - .25f/c}, {2, 1, .25f});
    ramp.pose.m00 = ramp.pose.m22 = c;
    ramp.pose.m20 = s;
    ramp.pose.m02 = -s;
    const float steepCos = 1 / std::sqrt(5.f);
    auto &steep = model.box(L"steep", staticBody, 5, 0x20,
                            {0, 6.5f, .25f - .25f/steepCos}, {2, .75f, .25f});
    steep.pose.m00 = steep.pose.m22 = steepCos;
    steep.pose.m20 = 2 * steepCos;
    steep.pose.m02 = -2 * steepCos;
    check(model.AttachToPhysicsScene(test.scene), "character terrain");
    Walker actor(test, 0, 0);
    test.step();
    actor.walk("first_step", {0, 0, .8f}, 1, {1, 0, 1.05f}, 4);
    actor.walk("second_step", {1, 0, 1.05f}, 1, {2, 0, 1.3f}, 4);
    actor.walk("too_high", {2, 0, 1.3f}, 1, {2.19f, 0, 1.3f}, 5);
    actor.walk("down_steps", {2, 0, 1.3f}, -2, {0, 0, .8f}, 4);
    actor.walk("low_lintel", {0, -3, .8f}, .25f, {.25f, -3, .8f}, 4, nullptr, true);
    // Radius is measured along the support normal, skin along travel.
    const float support = .49f + .21f/c + .1f;
    actor.walk("uphill", {0, 4, .25f + support}, .5f, {.5f, 4, .5f + support}, 4);
    actor.walk("downhill", {.5f, 4, .5f + support}, -.5f, {0, 4, .25f + support}, 4);
    const Vector3f start(0, 6.5f, .25f + .49f + .21f/steepCos + .1f);
    actor.walk("steep_short", start, .04f, start, 5);
    actor.walk("steep", start, .1f, start, 5);
    actor.walk("steep_long", start, .3f, start, 5);
    actor.walk("steep_down", start, -.1f, {-.1f, 6.5f, start.z - .2f}, 4);
    actor.release();
    check(model.DetachFromPhysicsScene(test.scene), "character terrain teardown");
    test.step();
}
} // namespace

int physicsBindingCheck()
{
    if (!Multithreading::ThreadManager::Create()) return 1;
    auto *manager = PhysicsManager::Get();
    int status = 1;
    try {
        check(manager->Initialize(false, true), "physics initialization");
        const auto before = manager->GetNbScenes();
        invalidGeometry();
        actorBinding();
        ragdoll();
        contacts();
        materials();
        controller();
#ifdef DAO_ENGINE_BOX3D
        std::fprintf(stderr, "binding provider BOX3D\n");
#else
        std::fprintf(stderr, "binding provider PHYSX\n");
#endif
        movingCharacters();
        movingObstacles();
        characterTerrain();
        placeableTriggers(false);
        placeableTriggers(true);
        invalidCloth();
        clothBinding();
        check(manager->GetNbScenes() == before, "scene release");
        std::fprintf(stderr, "Campaign physics binding check passed\n");
        status = 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Campaign physics binding check failed. %s\n", e.what());
    }
    manager->Shutdown();
    Multithreading::ThreadManager::Destroy();
    return status;
}
} // namespace dao::bench
