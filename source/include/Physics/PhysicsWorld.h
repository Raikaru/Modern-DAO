#pragma once

#include "Physics/IPhysicsWorld.h"
#include "ECBase/ECDynArray.h"

#ifndef DAO_ENGINE_BOX3D
class NxPhysicsSDK;
#endif

namespace Physics
{
class PhysicsWorld : public IPhysicsWorld
{
  public:
#ifdef DAO_ENGINE_BOX3D
    PhysicsWorld() : scenes(0), unk14(0), unk18(0), updatePending(false) {}
#else
    PhysicsWorld(NxPhysicsSDK *);
#endif
    virtual ~PhysicsWorld();
    virtual void BeginUpdate();
    virtual void UpdateScene(IPhysicsScene *);
    virtual PhysicsScene *CreateScene(bool);
    virtual void vfunction5(IPhysicsScene *, ISimulatable *);
    virtual void vfunction6(IPhysicsScene *, ISimulatable *);
    virtual void ReleaseScene(IPhysicsScene *);
    virtual void UpdateDebugLines(IPhysicsScene *);
    virtual void AddImpulseToAllActors(unsigned int, float *, float *);
    virtual void AddRadialImpulse(unsigned int index, const float *position, float magnitude, float radius);
    void StepScene(PhysicsScene *);
    ECBase::ECDynArray<PhysicsScene *> scenes;
    int unk14;
    int unk18;
    bool updatePending;
#ifndef DAO_ENGINE_BOX3D
    NxPhysicsSDK *physicsSdk;
#endif
};
} // namespace Physics
