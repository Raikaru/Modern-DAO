#include "PCH/PhysicsPCH.h"
#include "Math/MathEpsilon.h"
#include "Physics/PhysicsContactReport.h"
#include <vector>
#if defined(_WIN32) && !defined(WIN32)
#define WIN32
#endif
#include <NxPhysics.h>
#include "Physics/NxConversions.h"
#include "Physics/PhysicsUserRecord.h"

// FUNCTION: 0x0083A0D0
Physics::PhysicsContactReport::~PhysicsContactReport()
{
}

// FUNCTION: 0x0083A0F0 Physics::PhysicsContactReport::`scalar deleting destructor'
// FUNCTION: 0x0083A110
Physics::PhysicsContactReport::PhysicsContactReport()
{
}

// folded into Stub::ReturnTrue_8 0x00821560
bool Physics::PhysicsContactReport::AcceptContactPair(NxContactPair &pair, NxU32 events)
{
    return true;
}

// FUNCTION: 0x0083A170
void Physics::PhysicsContactReport::onContactNotify(NxContactPair &pair, NxU32 events)
{
    if (!AcceptContactPair(pair, events))
        return;
    NxContactStreamIterator it(pair.stream);
    while (it.goNextPair())
    {
        while (it.goNextPatch())
        {
            Contact rec;
            const auto &normal = it.getPatchNormal();
            rec.normal = {normal.x, normal.y, normal.z};
            while (it.goNextPoint())
            {
                rec.ownerA = GetActorOwner(pair.actors[0]);
                rec.ownerB = GetActorOwner(pair.actors[1]);
                const auto &point = it.getPoint();
                rec.point = {point.x, point.y, point.z};
                contacts.push_back(rec);
            }
        }
    }
}
