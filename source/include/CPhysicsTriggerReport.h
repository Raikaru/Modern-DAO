#pragma once
#include "Physics/IPhysicsTriggerReport.h"

class CPhysicsTriggerReport : public Physics::IPhysicsTriggerReport
{
  public:
    virtual void OnTrigger(Physics::TriggerEventObjImp *a, unsigned int flags, Physics::TriggerEventObjImp *b, unsigned int c, unsigned int d);
};
