#include "PCH/PhysicsPCH.h"
#include "box/access.h"
#include "box/cloth.h"
#include "physics/queries.h"
#include "EC/ITimer.h"
#include "Multithreading/ScopedLock.h"
#include "Physics/ISimulatableNode.h"
#include "Physics/MaterialPrototype.h"
#include "Physics/PhysicsCloth.h"
#include "Physics/PhysicsControllerCapsule.h"
#include "Physics/PhysicsManager.h"
#include "Physics/PhysicsObject.h"
#include "Physics/PhysicsScene.h"
#include "Physics/PhysicsTrigger.h"
#include "Physics/StaticPhysicsStream.h"
#ifdef DAO_CAMPAIGN_TRACE
#include "campaign_trace.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace dao::campaign {
collision::World &world(Physics::PhysicsScene &scene) { return scene.simulation; }

collision::ShapeInfo shapeOf(Physics::ShapeRef shape)
{
    const auto *ref = shape.Get();
    if (!ref || !ref->scene->simulation.hasBody(ref->body)) return {};
    return ref->scene->simulation.shapeInfo(ref->body, ref->index);
}

collision::Pose worldPose(const collision::Pose &p, const collision::Pose &local)
{
    using collision::Vec3;
    auto rotate = [&](Vec3 v) {
        return Vec3{p.right.x*v.x + p.forward.x*v.y + p.up.x*v.z,
                    p.right.y*v.x + p.forward.y*v.y + p.up.y*v.z,
                    p.right.z*v.x + p.forward.z*v.y + p.up.z*v.z};
    };
    const auto d = rotate(local.position);
    return {rotate(local.right), rotate(local.forward), rotate(local.up),
            {p.position.x + d.x, p.position.y + d.y, p.position.z + d.z}};
}
} // namespace dao::campaign

namespace Physics {
using namespace dao::collision;
using Multithreading::ScopedLock;
namespace settings = dao::port::physics;

PhysicsScene::PhysicsScene(PhysicsWorld *parent, bool enabled)
    : mutex(true, 7), simulation(Area{}), world(parent), simulationEnabled(enabled)
{
    simulation.configure(settings::maxStep, settings::maxIterations, false);
    defaultTest = std::make_unique<MaterialPrototype>();
    defaultTest->name.Assign(L"DefaultTest");
    defaultTest->dynamicFriction = defaultTest->staticFriction = .5f;
    defaultTest->restitution = .7f;
    CreateMaterial(defaultTest.get());

    auto *manager = PhysicsManager::Get();
    manager->Lock(true);
    manager->scenes.push_back(this);
    manager->Unlock();
}

PhysicsScene::~PhysicsScene()
{
    auto *manager = PhysicsManager::Get();
    manager->Lock(true);
    auto &list = manager->scenes;
    list.erase(std::remove(list.begin(), list.end(), this), list.end());
    manager->Unlock();
    triggers = nullptr;
    collectReleases();
    dao::campaign::clearCloth(*this);
    while (!controllers.empty()) delete controllers.back();
    while (!actors.empty()) delete actors.back();
}

void PhysicsScene::Register(BodyId id, BodyOwner owner)
{
    owners.emplace(id, owner);
}

BodyOwner PhysicsScene::Owner(BodyId id) const
{
    const auto found = owners.find(id);
    return found != owners.end() ? found->second : BodyOwner{};
}

void PhysicsScene::Remove(BodyId id)
{
    if (auto *actor = Owner(id).actor) {
        contacts.erase(std::remove_if(contacts.begin(), contacts.end(), [actor](const Contact &c) {
            return c.ownerA == actor || c.ownerB == actor;
        }), contacts.end());
    }
    owners.erase(id);
    if (simulation.hasBody(id)) simulation.removeBody(id);
}

PhysicsObject *PhysicsScene::CreatePhysicsObject(const float *, ISimulatable *owner)
{
    return new PhysicsObject(this, owner);
}

PhysicsActor *PhysicsScene::CreateActor(RigidBodyPrototype *desc)
{
    auto actor = std::make_unique<PhysicsActor>(nullptr, this);
    if (!actor->Create(desc, nullptr, 0, true)) return nullptr;
    return actor.release();
}

PhysicsTrigger *PhysicsScene::CreateTrigger(RigidBodyPrototype *desc, int)
{
    auto *actor = CreateActor(desc);
    return actor ? new PhysicsTrigger(actor) : nullptr;
}

void PhysicsScene::QueueObjectRelease(IPhysicsActor *actor)
{
    ScopedLock lock(&mutex, true);
    actor->ReleaseOwner();
    actor->RemoveFromScene();
    releasedActors.push_back(actor);
}

void PhysicsScene::QueueControllerRelease(IPhysicsController *controller)
{
    ScopedLock lock(&mutex, true);
    releasedControllers.push_back(controller);
}

void PhysicsScene::QueueClothRelease(PhysicsCloth *cloth)
{
    ScopedLock lock(&mutex, true);
    dao::campaign::detachCloth(*cloth);
    releasedCloths.push_back(cloth);
}

void PhysicsScene::collectReleases()
{
    // A render node can already have a new binding when the old body is
    // destroyed. Node back-references are severed at queue time.
    auto drain = [](auto &queue) {
        while (!queue.empty()) {
            auto *item = queue.back();
            queue.pop_back();
            delete item;
        }
    };
    drain(releasedCloths);
    drain(releasedControllers);
    drain(releasedActors);
}

void PhysicsScene::Simulate()
{
    ScopedLock lock(&mutex, true);
    contacts.clear();
    collectReleases();
    pending = false;
    if (!simulationEnabled) return;
    const auto dt = PhysicsManager::Get()->GetTimer()->GetDeltaSeconds();
    // The campaign uses the fixed 30 Hz policy. Keep its original time cap,
    // carry and pause behavior. Box3D submission completes under the scene lock.
    const auto step = dao::port::simulation::plan(dt, 0, false, paused);
    simulation.submit(step.seconds);
    pending = true;
}

void PhysicsScene::FetchResults()
{
    ScopedLock lock(&mutex, true);
    if (!pending) return;
    pending = false;
    const auto count = simulation.finish();
#ifdef DAO_CAMPAIGN_TRACE
    dao::bench::UpdateTrace::steps(count);
#endif
    if (!count) return;
    for (unsigned i = 0; i < count; ++i)
        dao::campaign::advanceCloth(*this, settings::maxStep, {0, 0, settings::gravity});
    reportEvents();
    for (auto *actor : actors)
        if (actor->IsDynamic() && actor->node) actor->node->MarkPhysicsMoved();
    dao::campaign::updateClothNodes(*this);
}

void PhysicsScene::Step()
{
    ScopedLock lock(&mutex, true);
    Simulate();
    FetchResults();
}

void PhysicsScene::PostFetchResults() {}

void PhysicsScene::clearStatic()
{
    for (auto id : staticBodies) simulation.removeBody(id);
    staticBodies.clear();
    staticData.clear();
    staticLoaded = false;
}

bool PhysicsScene::LoadStaticPhysics(void *data, bool xml)
{
    if (!data || xml) return false;
    const auto length = StaticStream::Read(data);
    if (length < 16 || length > INT32_MAX) return false;
    ScopedLock lock(&mutex, true);
    try {
        const auto *begin = static_cast<unsigned char *>(data);
        std::vector<unsigned char> bytes(begin, begin + length);
        auto incoming = simulation.addArea(Area::decode(bytes.data(), bytes.size()));
        // Keep an existing scene intact on a bad archive or failed conversion.
        clearStatic();
        staticData = std::move(bytes);
        staticBodies = std::move(incoming);
        staticLoaded = true;
        return true;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Box3D static collection failed: %s\n", e.what());
        return false;
    }
}

bool PhysicsScene::SaveStaticPhysics(Pathfinding::Grid *, void **out, int *size, bool remove)
{
    ScopedLock lock(&mutex, true);
    // Preserve immutable PC area records byte-for-byte. No platform-specific
    // pointers or solver objects are written to the campaign's data stream.
    if (!out || !size || !staticLoaded) return false;
    *out = ::operator new(staticData.size());
    *size = static_cast<int>(staticData.size());
    std::memcpy(*out, staticData.data(), staticData.size());
    if (remove) clearStatic();
    return true;
}

unsigned PhysicsScene::materialIndex(const ECBase::ECString &name) const
{
    for (size_t i = materials.size(); i; --i)
        if (materials[i - 1] && materials[i - 1]->name == name) return static_cast<unsigned>(i);
    return 0;
}

MaterialPrototype *PhysicsScene::material(unsigned index) const
{
    return index && index <= materials.size() ? materials[index - 1] : nullptr;
}

unsigned PhysicsScene::CreateMaterial(MaterialPrototype *prototype)
{
    ScopedLock lock(&mutex, true);
    if (!prototype || prototype->name.EqualsNoCase(L"BADNAME")) return 0;
    materials.push_back(prototype);
    return static_cast<unsigned>(materials.size());
}

void PhysicsScene::ReleaseMaterial(ECBase::ECString *name)
{
    ScopedLock lock(&mutex, true);
    if (auto id = materialIndex(*name)) materials[id - 1] = nullptr;
}

void PhysicsScene::ReleaseMaterialAndPrototype(ECBase::ECString *name)
{
    ScopedLock lock(&mutex, true);
    if (auto id = materialIndex(*name)) {
        auto *p = materials[id - 1];
        materials[id - 1] = nullptr;
        if (p != defaultTest.get()) delete p;
    }
}

void PhysicsScene::ReleaseAllMaterials()
{
    ScopedLock lock(&mutex, true);
    materials.clear();
}

void PhysicsScene::AddImpulseToAllActors(float *impulse, float *at)
{
    ScopedLock lock(&mutex, true);
    for (auto *actor : actors)
        if (actor->IsDynamic() && simulation.hasBody(actor->body))
            simulation.impulse(actor->body, {impulse[0], impulse[1], impulse[2]}, Vec3{at[0], at[1], at[2]});
}

void PhysicsScene::AddRadialImpulse(const float *at, float magnitude, float radius)
{
    ScopedLock lock(&mutex, true);
    if (!(radius > 0)) return;
    const Vec3 center{at[0], at[1], at[2]};
    QueryFilter filter;
    filter.statics = false;
    for (const auto &hit : overlap(simulation, QueryShape::sphere(center, radius), filter)) {
        if (hit.info.type != BodyType::dynamic) continue;
        const auto id = hit.info.body;
        const auto &shape = simulation.actor(id).shapes[hit.info.shape];
        auto p = dao::campaign::worldPose(simulation.state(id).pose, shape.local).position;
        const float x = p.x - center.x, y = p.y - center.y, z = p.z - center.z;
        const float length = std::sqrt(x*x + y*y + z*z);
        if (!(length > 0)) continue;
        const float s = magnitude / length;
        simulation.impulse(id, {x*s, y*s, z*s}, center);
    }
}
} // namespace Physics
