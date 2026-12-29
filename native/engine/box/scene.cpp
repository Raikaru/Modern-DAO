#include "PCH/PhysicsPCH.h"
#ifdef DAO_CONTROLLER_RECORD
#include "controller_record.h"
#endif
#include "box/access.h"
#include "box/cloth.h"
#include "box/opf.h"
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
#include "physics/step_trace.h"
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
#ifdef DAO_CAMPAIGN_TRACE
    dao::collision::diagnostic::StepTrace trace;
#endif
    for (unsigned i = 0; i < count; ++i)
        dao::campaign::advanceCloth(*this, settings::maxStep, {0, 0, settings::gravity});
#ifdef DAO_CAMPAIGN_TRACE
    const auto cloth = trace.elapsed();
#endif
    reportEvents();
#ifdef DAO_CAMPAIGN_TRACE
    const auto callbacks = trace.elapsed();
#endif
    for (auto *actor : actors)
        if (actor->IsDynamic() && actor->node) actor->node->MarkPhysicsMoved();
    dao::campaign::updateClothNodes(*this);
#ifdef DAO_CAMPAIGN_TRACE
    if (trace) {
        const auto publish = trace.elapsed();
        std::fprintf(stderr, "scene physics_fetch %lld %u %lld %lld %lld %zu %zu %zu\n",
                     trace.start, count, cloth, callbacks, publish, activeCloths.size(), actors.size(), controllers.size());
        size_t triggers = 0, sameOwner = 0, unowned = 0, contacts = 0;
        using dao::collision::EventType;
        for (const auto &event : simulation.events()) {
            if (event.type == EventType::triggerEnter || event.type == EventType::triggerStay ||
                event.type == EventType::triggerLeave) {
                ++triggers;
                if (event.a.objectId == -1 || event.b.objectId == -1) ++unowned;
                else if (event.a.objectId == event.b.objectId) ++sameOwner;
            } else ++contacts;
        }
        std::fprintf(stderr, "scene physics_events %lld %zu %zu %zu %zu\n",
                     trace.start, triggers, sameOwner, unowned, contacts);
    }
#endif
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
    if (!data) return false;
    const auto length = StaticStream::Read(data);
    if (length < 16 || length > INT32_MAX || (xml && length > dao::campaign::maxOpfSize)) return false;
    ScopedLock lock(&mutex, true);
    try {
        const auto *begin = static_cast<unsigned char *>(data);
        std::vector<unsigned char> bytes(begin, begin + length);
        auto incoming = simulation.addArea(xml ? dao::campaign::decodeOpf(bytes.data(), bytes.size())
                                               : Area::decode(bytes.data(), bytes.size()));
        // Keep an existing scene intact on a bad archive or failed conversion.
        clearStatic();
        staticData = std::move(bytes);
        staticBodies = std::move(incoming);
        staticLoaded = true;
#ifdef DAO_CONTROLLER_RECORD
        if (!xml) dao::bench::moves::loaded(this, staticData.data(), staticData.size());
#endif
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
    const auto it = materialNames.find(name);
    return it == materialNames.end() ? 0 : it->second.back();
}

const SurfaceMaterial *PhysicsScene::material(unsigned index) const
{
    if (!index || index > materials.size() || !materials[index - 1].prototype) return nullptr;
    return &materials[index - 1].surface;
}

unsigned PhysicsScene::CreateMaterial(MaterialPrototype *prototype)
{
    ScopedLock lock(&mutex, true);
    if (!prototype || prototype->name.EqualsNoCase(L"BADNAME")) return 0;
    if (unsigned(prototype->frictionCombineMode) > unsigned(CombineMode::maximum) ||
        unsigned(prototype->restitutionCombineMode) > unsigned(CombineMode::maximum)) return 0;
    // Box3D provides one isotropic Coulomb coefficient. The campaign's
    // particle emitters author the sliding coefficient independently.
    const SurfaceMaterial surface{prototype->dynamicFriction, prototype->restitution,
                                  CombineMode(prototype->frictionCombineMode),
                                  CombineMode(prototype->restitutionCombineMode)};
    if (!surface.valid()) return 0;
    unsigned id;
    if (freeMaterials.empty()) {
        materials.push_back({prototype, surface});
        id = static_cast<unsigned>(materials.size());
    } else {
        id = freeMaterials.back();
        freeMaterials.pop_back();
        materials[id - 1] = {prototype, surface};
    }
    // The last registration wins even when it reuses a lower index.
    materialNames[prototype->name].push_back(id);
    return id;
}

MaterialPrototype *PhysicsScene::unregisterMaterial(const ECBase::ECString &name)
{
    const auto it = materialNames.find(name);
    if (it == materialNames.end()) return nullptr;
    auto &ids = it->second;
    const unsigned id = ids.back();
    freeMaterials.push_back(id);
    ids.pop_back();
    if (ids.empty()) materialNames.erase(it);
    auto *prototype = materials[id - 1].prototype;
    materials[id - 1] = {};
    return prototype;
}

void PhysicsScene::ReleaseMaterial(ECBase::ECString *name)
{
    ScopedLock lock(&mutex, true);
    if (name) unregisterMaterial(*name);
}

void PhysicsScene::ReleaseMaterialAndPrototype(ECBase::ECString *name)
{
    ScopedLock lock(&mutex, true);
    auto *p = name ? unregisterMaterial(*name) : nullptr;
    if (p != defaultTest.get()) delete p;
}

void PhysicsScene::ReleaseAllMaterials()
{
    ScopedLock lock(&mutex, true);
    materials.clear();
    freeMaterials.clear();
    materialNames.clear();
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
