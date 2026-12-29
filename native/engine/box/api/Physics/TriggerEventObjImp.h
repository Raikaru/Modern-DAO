#pragma once
#include "Physics/TriggerEventObj.h"
#include "Physics/PhysicsUserRecord.h"
#include "Math/Vector3f.h"
#include "physics/bodies.h"

namespace Physics {
struct TriggerEventObjImp final : TriggerEventObj {
    TriggerEventObjImp(const dao::collision::ShapeInfo &shape, const dao::collision::BodyState &state,
                       IPhysicsActor *owner, CCObject *controllerUser);
    void ReadShape() override;
    void *GetActorUserData() override;
    unsigned int ObjectId() const { return GetActorObjectId(actor); }
    CCObject *ControllerUser() const { return GetControllerUser(actor); }

    TriggerActor *actor = nullptr;
    Vector3f linearVelocity, globalPosition;
    unsigned actorGroup, groupsMaskBits0;

  private:
    TriggerActor record;
};
} // namespace Physics
