#pragma once

#include "Graphics/IMemoryFootprint.h"
#include "Physics/ISimulatableNode.h"

#ifndef DAO_ENGINE_BOX3D
class NxCloth;
class NxClothMesh;
#endif

namespace GraphicsStructures
{
class ClothDescription;
}

namespace Math
{
class Sphere;
} // namespace Math

namespace Physics
{
class IPhysicsCloth : public Graphics::IMemoryFootprint
{
};
struct MeshFootprint;
#ifdef DAO_ENGINE_BOX3D
struct ClothBinding;
#endif
class PhysicsObject;
class PhysicsScene;
class PhysicsCloth : public IPhysicsCloth
{
  public:
    PhysicsCloth(GraphicsStructures::ClothDescription *, MeshFootprint *, PhysicsObject *, ISimulatableNode *);
    virtual ~PhysicsCloth();
    virtual void GetMemoryFootprint(int *, int *);
    void FreeMeshData();
    void PutToSleep();
    bool IsDynamic();
    void SetStatic();
    void ClearStatic();
    void WakeUp();
    void ApplyWind(float x, float y, float z, bool wake);
    bool CreateClothMesh();
    void AttachToShapes();
    void GetBoundingSphere(Math::Sphere *);
#ifndef DAO_ENGINE_BOX3D
    bool CreateNxCloth();
#endif
    bool Create(int);
    GraphicsStructures::ClothDescription *description;
    MeshFootprint *meshData; // +0x08, passed to CopyNamedDesc and released by FreeMeshData
    PhysicsObject *physicsObject;
    PhysicsScene *scene;
    ISimulatableNode *simulatableNode;
#ifdef DAO_ENGINE_BOX3D
    ClothBinding *binding;
#else
    NxCloth *nxCloth;
    NxClothMesh *nxClothMesh;
#endif
    int collisionGroup;
};
} // namespace Physics
