#pragma once

class CCObject;
namespace Physics {
class IPhysicsActor;

// Trigger handlers run synchronously. Keep the game's object ID and owner
// separate from the character pointer that group 4 stores as actor data.
struct TriggerActor {
    unsigned objectId;
    unsigned group;
    IPhysicsActor *owner;
    CCObject *controllerUser;
};

inline CCObject *GetControllerUser(const TriggerActor *actor)
{
    return actor && actor->group == 4 ? actor->controllerUser : nullptr;
}

inline unsigned GetActorObjectId(const TriggerActor *actor)
{
    return actor ? actor->objectId : ~0u;
}
} // namespace Physics
