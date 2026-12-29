#pragma once

namespace Physics
{
struct TriggerEventObjImp;
class IPhysicsTriggerReport
{
  public:
    virtual ~IPhysicsTriggerReport()
    {
    }
    virtual void OnTrigger(TriggerEventObjImp *a, unsigned int flags, TriggerEventObjImp *b, unsigned int c, unsigned int d) = 0;
    // General listeners can observe overlaps between shapes on the same
    // game object. A listener with a narrower contract can opt out.
    virtual bool NeedsSelfOverlaps() const { return true; }
};
} // namespace Physics
