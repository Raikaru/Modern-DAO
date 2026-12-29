#pragma once
#include "Math/Vector4f.h"
#include "Physics/IPhysicsController.h"
#include "physics/queries.h"

namespace Physics {
class PhysicsScene;

// The creature code keeps the concrete capsule type to resize its controller.
// Both descriptors share the scene registration, movement and report logic.
class PhysicsControllerCapsule final : public IPhysicsController {
  public:
    PhysicsControllerCapsule(PhysicsScene *, const dao::collision::ControllerSettings &, dao::collision::Vec3);
    ~PhysicsControllerCapsule() override;
    void GetMemoryFootprint(int *, int *) override;
    int GetType() override { return config.kind == dao::collision::Kind::capsule ? 0 : 1; }
    void QueueRelease() override;
    void Move(const Math::Vector4f &, unsigned, float, unsigned &, float, const unsigned *) override;
    void SetCollision(bool) override;
    bool GetCollision(int) override { return collisionEnabled; }
    bool SetPosition(const float *) override;
    Math::Vector4f GetDebugPosition() override;
    void SetStepOffset(float) override;
    void SetCollisionEnabled(bool) override;
    void SetInteraction(int) override;
    int GetInteraction() override { return interaction; }
    void ReportSceneChanged() override;
    bool IsCollidingDown() override { return flags & 4; }
    bool IsCollidingSides() override { return flags & 1; }
    bool IsCollidingUp() override { return flags & 2; }
    void SetUserObject(IControllerHitHandler *value) override { handler = value; }
    IControllerHitHandler *GetUserObject() override { return handler; }
    void SetTrigger(bool) override;
    void SetActorUserData(void *) override;
    void *GetActorUserData() const { return userData; }
    void SetActorGroup(int) override;
    void SetShapesGroup(int) override;
    void SetGroupsMask(unsigned) override;
    float GetRadius() const { return config.radius; }
    bool SetRadius(float);
    float GetHeight() const { return config.height; }
    bool SetHeight(float);
    dao::collision::Vec3 GetExtents() const { return config.extents; }
    bool SetExtents(const float *);

    PhysicsScene *scene;
    dao::collision::BodyId body;

  private:
    void setActorCollision(bool);
    void refreshObjectId();
    void resize(const dao::collision::ControllerSettings &);
    void report(const dao::collision::ControllerMotion &);
    dao::collision::ControllerSettings config;
    dao::collision::Vec3 position;
    unsigned flags = 4;
    int interaction = 0;
    bool collisionEnabled = true, queued = false;
    IControllerHitHandler *handler = nullptr;
    void *userData = nullptr;
};
} // namespace Physics
