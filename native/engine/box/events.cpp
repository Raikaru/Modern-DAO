#include "PCH/PhysicsPCH.h"
#include "Physics/PhysicsScene.h"
#include "Physics/PhysicsControllerCapsule.h"
#include "Physics/PhysicsTrigger.h"
#include "Physics/IPhysicsTriggerReport.h"
#include "Physics/TriggerEventObjImp.h"
#include "Multithreading/ScopedLock.h"

namespace Physics {
namespace {
using namespace dao::collision;

TriggerEventObjImp triggerObject(PhysicsScene &scene, const ShapeInfo &shape, const TriggerMotion &motion)
{
    // A leave event can outlive either body. Preserve its shape metadata
    // without borrowing a released controller's CCObject pointer.
    const bool live = scene.simulation.hasBody(shape.body);
    const auto owner = live ? scene.Owner(shape.body) : BodyOwner{};
    auto *user = owner.controller ? static_cast<CCObject *>(owner.controller->GetActorUserData()) : nullptr;
    BodyState state;
    state.position = motion.position;
    state.velocity = motion.velocity;
    return {shape, state, owner.actor, user};
}

bool reportsContacts(const CollisionEvent &event)
{
    // PhysicsScene installs contact notifications for two actor group
    // pairs. Shape groups independently control collision filtering.
    const auto lo = std::min(event.a.actorGroup, event.b.actorGroup);
    const auto hi = std::max(event.a.actorGroup, event.b.actorGroup);
    return (lo == 5 && hi == 6) || (lo == 4 && hi == 8);
}
} // namespace

Contact Contact::s_empty{};

PhysicsTrigger::PhysicsTrigger(PhysicsActor *value) : actor(value) {}
PhysicsTrigger::~PhysicsTrigger() { delete actor; }

TriggerEventObjImp::TriggerEventObjImp(const ShapeInfo &shape, const BodyState &state,
                                       IPhysicsActor *owner, CCObject *user)
    : linearVelocity(state.velocity.x, state.velocity.y, state.velocity.z),
      globalPosition(state.position.x, state.position.y, state.position.z),
      actorGroup(shape.actorGroup), groupsMaskBits0(shape.mask),
      record{static_cast<unsigned>(shape.objectId), shape.actorGroup, owner, user}
{
}

void TriggerEventObjImp::ReadShape()
{
    actor = &record;
}

void *TriggerEventObjImp::GetActorUserData()
{
    if (!actor) return nullptr;
    if (actor->group == 4) return actor->controllerUser;
    return actor;
}

void PhysicsScene::SetTriggerReport(IPhysicsTriggerReport *report)
{
    Multithreading::ScopedLock lock(&mutex, true);
    triggers = report;
    simulation.setSelfTriggerEvents(!report || report->NeedsSelfOverlaps());
}

void PhysicsScene::reportEvents()
{
    if (suppressEvents) return;
    for (const auto &event : simulation.events()) {
        unsigned phase;
        switch (event.type) {
        case EventType::contactBegin:
        case EventType::contactStay: {
            if (!reportsContacts(event)) continue;
            const auto p = event.point, n = event.normal;
            // Overlap-only shapes have no contact patch to send to emitters.
            if (n.x == 0 && n.y == 0 && n.z == 0) continue;
            // DAO's contact stream normal points from actor B towards A.
            contacts.push_back({Owner(event.a.body).actor, Owner(event.b.body).actor,
                                {p.x, p.y, p.z}, {-n.x, -n.y, -n.z}});
            continue;
        }
        case EventType::contactEnd:
            continue;
        // The gameplay callback uses enter, stay, leave in this order.
        // The stored shape flags have a different order.
        case EventType::triggerEnter: phase = 1; break;
        case EventType::triggerStay: phase = 2; break;
        case EventType::triggerLeave: phase = 4; break;
        }
        if (!triggers) continue;
        auto a = triggerObject(*this, event.a, event.motionA);
        auto b = triggerObject(*this, event.b, event.motionB);
        triggers->OnTrigger(&a, event.a.mask, &b, event.b.mask, phase);
    }
}

void PhysicsScene::GetContacts(IPhysicsActor *filter, ECBase::ECDynArray<Contact> *out)
{
    Multithreading::ScopedLock lock(&mutex, true);
    if (!filter) {
        out->assign(contacts.begin(), contacts.end());
        return;
    }
    // The filtered APIs append in reverse order. The unfiltered API above
    // replaces the caller's array in report order.
    for (auto it = contacts.rbegin(); it != contacts.rend(); ++it)
        if (it->ownerA == filter || it->ownerB == filter)
            out->push_back(*it);
}

void PhysicsScene::GetFilteredContacts(ECBase::ECDynArray<Contact> *out)
{
    Multithreading::ScopedLock lock(&mutex, true);
    for (auto it = contacts.rbegin(); it != contacts.rend(); ++it)
        if ((it->ownerA && it->ownerA->Slot17()) || (it->ownerB && it->ownerB->Slot17()))
            out->push_back(*it);
}
} // namespace Physics
