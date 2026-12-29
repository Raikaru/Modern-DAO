#pragma once

#include "Physics/IPhysicsJoint.h"
#include "physics/bodies.h"

namespace Physics {
class PhysicsScene;

// The creating actor owns this wrapper. Either endpoint can be released
// before the wrapper, so resolve game actors by stable ID on every query.
class Joint final : public IPhysicsJoint {
  public:
    Joint(PhysicsScene &scene, const dao::collision::JointOptions &options);
    ~Joint() override;
    Joint(const Joint &) = delete;
    Joint &operator=(const Joint &) = delete;

    void GetActors(IPhysicsActor **a, IPhysicsActor **b) override;
    const wchar_t *SetProperty(ECBase::ECString &name, const ECBase::ECString &value) override;

  private:
    PhysicsScene &scene;
    dao::collision::JointOptions options;
    dao::collision::JointId id;
};
} // namespace Physics
