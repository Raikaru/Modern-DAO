#pragma once

#include "Physics/PhysicsActor.h"
namespace GraphicsStructures { class PhysicsSpriteParticle; }

namespace Physics {
class PhysicsParticleActor final : public PhysicsActor {
  public:
    explicit PhysicsParticleActor(PhysicsScene *s) : PhysicsActor(nullptr, s) {}
    ~PhysicsParticleActor() override;
    bool Create(const float *position, const float *velocity, float gravity, RigidBodyPrototype *,
                GraphicsStructures::PhysicsSpriteParticle *, int group);
    bool Slot17() override { return true; }
    void ClearEmitter() { owner = nullptr; }
    void SetSphereRadius(float radius);
    GraphicsStructures::PhysicsSpriteParticle *GetOwner() { return owner; }
    void SetOwner(GraphicsStructures::PhysicsSpriteParticle *v) { owner = v; }
  private:
    GraphicsStructures::PhysicsSpriteParticle *owner = nullptr;
};
} // namespace Physics
