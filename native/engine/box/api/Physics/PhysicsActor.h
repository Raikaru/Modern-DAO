#pragma once
#include "Physics/IPhysicsActor.h"
#include "ECBase/ECString.h"
#include "physics/bodies.h"

class Quaternion;
namespace Physics {
class PhysicsScene;
class PhysicsObject;
class PhysicsActor;
class Joint;
struct JointPrototype;
class LinkedObjectPrototype;
class RigidBodyPrototype;

struct BodyShape {
    PhysicsScene *scene;
    dao::collision::BodyId body;
    size_t index;
    ECBase::ECString name;
};
struct ShapeRef {
    BodyShape *ptr = nullptr;
    BodyShape *Get() const { return ptr; }
    ECBase::ECString &GetShapeName(ECBase::ECString *);
    float Volume() const;
    bool AllowsEmitterSpawn() const;
};

class PhysicsActor : public IPhysicsActor {
  public:
    PhysicsActor(PhysicsObject *, PhysicsScene *);
    ~PhysicsActor() override;
    void GetMemoryFootprint(int *, int *) override;
    Math::Matrix4x4f GetGlobalPose() override;
    void SetGlobalPose(const float *) override;
    void AddForceAtPos(const float *, const float *, int) override;
    void AddForceAtLocalPos(const float *, const float *, int) override;
    void AddLocalForceAtPos(const float *, const float *, int) override;
    void AddLocalForceAtLocalPos(const float *, const float *, int) override;
    void AddForce(const float *, int) override;
    void AddLocalForce(const float *, int) override;
    void AddTorque(const float *, int) override;
    void AddLocalTorque(const float *, int) override;
    void SetKinematic(bool) override;
    int GetMode() override { return bodyType; }
    bool IsDynamic() override { return bodyType == 0; }
    bool IsKinematic() override { return bodyType == 1; }
    bool IsStatic() override { return bodyType == 2; }
    bool Slot17() override { return false; }
    ISimulatable *GetOwnerSimulatable() override;
    void SetSimulatableNode(ISimulatableNode *v) override { node = v; }
    ISimulatableNode *GetSimulatableNode() override { return node; }
    void GetJointsWithActor(IPhysicsActor *, ECBase::ECDynArray<IPhysicsJoint *> &) override;
    void SetGroupsMaskBits(unsigned, bool) override;
    bool HasGroupsMaskBits(unsigned) override;
    void SetGroupsMask(unsigned) override;
    unsigned GetGroupsMask() override;
    int GetActorGroup() override { return actorGroup; }
    Vector3f *GetRandomPointInside(Vector3f *) override;
    void ReleaseOwner() override;
    void RemoveFromScene() override;
    void SetRoomId(int) override;
    int Slot32();
    ECBase::ECString *GetName() { return &name; }
    void ConfigureSelection(unsigned objectId, unsigned groupsMask);
    bool Create(RigidBodyPrototype *, ISimulatableNode *, int group, bool forceStatic);
    void CreateJoints();
    void CreateLinkedObjects();
    void CreateTriggerShapes(float margin);
    void DisableCollisionWith(PhysicsActor &);
    void SetGlobalPosition(float *);
    void SetGlobalOrientation(Quaternion *);
    ShapeRef FindShapeByName(ECBase::ECString *);
    void GetRandomPointAndNormalInShape(BodyShape *, Vector3f *, Vector3f *);
    Vector3f *GetRandomPointInShape(Vector3f *, BodyShape *);

    PhysicsObject *object;
    PhysicsScene *scene;
    ISimulatableNode *node = nullptr;
    bool forceStatic = false;
    ECBase::ECString name;
    int bodyType = -1, actorGroup = 0;
    dao::collision::BodyId body = dao::collision::noBody;
    ECBase::ECDynArray<ShapeRef> shapes;
    std::vector<BodyShape> shapeData;
    std::vector<JointPrototype *> jointPrototypes;
    std::vector<LinkedObjectPrototype *> linkedObjectPrototypes;
    std::vector<Joint *> joints;

  protected:
    bool build(RigidBodyPrototype &, const dao::collision::Pose &, dao::collision::BodyOptions);
    void apply(const float *, const float *, int mode, bool localForce, bool localPoint, bool torque);
};
} // namespace Physics
