#pragma once

#include "Physics/IPhysicsScene.h"
#include "Physics/Contact.h"
#include "Multithreading/Mutex.h"
#include "physics/world.h"
#include "ECBase/ECString.h"
#include <map>
#include <memory>
#include <vector>
#include <unordered_map>

namespace Physics {
class PhysicsWorld;
class PhysicsCloth;
class PhysicsControllerCapsule;
class Joint;
struct BodyOwner {
    IPhysicsActor *actor = nullptr;
    PhysicsControllerCapsule *controller = nullptr;
};

class PhysicsScene final : public IPhysicsScene {
  public:
    explicit PhysicsScene(PhysicsWorld *world, bool enabled);
    ~PhysicsScene() override;
    PhysicsObject *CreatePhysicsObject(const float *, ISimulatable *) override;
    PhysicsTrigger *CreateTrigger(RigidBodyPrototype *, int) override;
    IPhysicsController *CreateController(SCtrlDesc *) override;
    bool RaycastClosestSegment(RaycastResult *, const float *, const float *, unsigned, bool) override;
    bool RaycastClosestSegmentMasked(RaycastResult *, const Math::Vector4f *, const Math::Vector4f *,
                                     unsigned, unsigned, bool) override;
    void RaycastAllSegment(std::vector<RaycastResult> *, const float *, const float *, unsigned, int, bool) override;
    bool RaycastClosestRay(RaycastResult *, const float *, const float *, unsigned, unsigned) override;
    void RaycastAllRay(std::vector<RaycastResult> *, const float *, const float *, unsigned, int) override;
    bool RaycastAnySegment(const Math::Vector4f *, const Math::Vector4f *, unsigned, bool) override;
    bool RaycastAnyRay(const float *, const float *, unsigned, bool) override;
    bool RaycastActor(RaycastResult *, PhysicsActor *, const float *, const float *, unsigned) override;
    using Hits = ECBase::ECDynArray<RaycastResult>;
    using Excluded = std::vector<unsigned int>;
    bool OverlapSphere(Hits *, const float *, float, unsigned, Excluded *) override;
    bool OverlapCapsule(const Math::Vector4f *, const Math::Vector4f *, float, unsigned, Hits *, Excluded *) override;
    bool OverlapBox(Hits *, const Math::Vector4f *, const Math::Vector4f *, float, float, unsigned, Excluded *) override;
    bool SweepCapsule(Hits *, const Math::Vector4f *, const Math::Vector4f *, float, unsigned, Excluded *) override;
    bool SweepBox(Hits *, const Math::Vector4f *, const Math::Vector4f *, float, float, unsigned, Excluded *) override;
    unsigned CreateMaterial(MaterialPrototype *) override;
    void ReleaseMaterial(ECBase::ECString *) override;
    void ReleaseMaterialAndPrototype(ECBase::ECString *) override;
    void ReleaseAllMaterials() override;
    void EnableSimulation() override { simulationEnabled = true; }
    void DisableSimulation() override { simulationEnabled = false; }
    bool IsSimulationEnabled() override { return simulationEnabled; }
    void Pause() override { paused = true; }
    void Resume() override { paused = false; }
    void SetTriggerReport(IPhysicsTriggerReport *r) override { triggers = r; }
    bool vfunction28() override { return !suppressed; }
    void vfunction29(bool v) override { suppressed = v; }
    void SetMuteActorPoseErrors(bool v) override { mutePoseErrors = v; }
    bool GetPromoteStaticToKinematic() override { return promoteStatic; }
    void SetPromoteStaticToKinematic(bool v) override { promoteStatic = v; }
    void GetContacts(IPhysicsActor *, ECBase::ECDynArray<Contact> *) override;
    void GetFilteredContacts(ECBase::ECDynArray<Contact> *) override;
    void LoadEnvStatPhys(Gff4::StructReader *) override;
    bool SaveStaticPhysics(Pathfinding::Grid *, void **, int *, bool) override;
    bool LoadStaticPhysics(void *, bool) override;
    bool IsStaticPhysicsLoaded() override { return staticLoaded; }

    void Step();
    void Simulate();
    void FetchResults();
    void PostFetchResults();
    void QueueObjectRelease(IPhysicsActor *);
    void QueueControllerRelease(IPhysicsController *);
    void QueueClothRelease(PhysicsCloth *);
    void AddImpulseToAllActors(float *, float *);
    void AddRadialImpulse(const float *, float, float);
    PhysicsActor *CreateActor(RigidBodyPrototype *);
    void Register(dao::collision::BodyId id, BodyOwner owner);
    void Remove(dao::collision::BodyId id);
    BodyOwner Owner(dao::collision::BodyId id) const;
    unsigned materialIndex(const ECBase::ECString &) const;
    const dao::collision::SurfaceMaterial *material(unsigned index) const;
    const auto &environment() const { return staticBodies; }
    size_t meshIndex(const unsigned char *data, size_t size, bool convex);

    Multithreading::Mutex mutex;
    dao::collision::World simulation;
    PhysicsWorld *world;
    std::vector<PhysicsCloth *> activeCloths;
    std::vector<PhysicsControllerCapsule *> controllers;
    std::vector<PhysicsActor *> actors;

  private:
    void collectReleases();
    MaterialPrototype *unregisterMaterial(const ECBase::ECString &);
    void reportEvents();
    void clearStatic();
    bool simulationEnabled, paused = false, staticLoaded = false, suppressEvents = false;
    bool suppressed = false, mutePoseErrors = false, promoteStatic = false;
    bool pending = false;
    IPhysicsTriggerReport *triggers = nullptr;
    std::unordered_map<dao::collision::BodyId, BodyOwner> owners;
    std::vector<dao::collision::BodyId> staticBodies;
    std::vector<unsigned char> staticData;
    struct GeometryCache {
        std::vector<unsigned char> bytes;
        size_t index;
        bool convex;
    };
    std::unordered_multimap<size_t, GeometryCache> geometry;
    struct SceneMaterial {
        MaterialPrototype *prototype = nullptr;
        dao::collision::SurfaceMaterial surface;
    };
    std::vector<SceneMaterial> materials;
    std::vector<unsigned> freeMaterials;
    std::map<ECBase::ECString, std::vector<unsigned>> materialNames;
    std::unique_ptr<MaterialPrototype> defaultTest;
    std::vector<Contact> contacts;
    std::vector<IPhysicsActor *> releasedActors;
    std::vector<IPhysicsController *> releasedControllers;
    std::vector<PhysicsCloth *> releasedCloths;
};
} // namespace Physics
