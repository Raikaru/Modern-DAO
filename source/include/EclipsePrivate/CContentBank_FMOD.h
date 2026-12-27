#pragma once

#include "CContentBank.h"

namespace FMOD
{
class EventProject;
}

namespace EclipsePrivate
{
class CContentBank_FMOD : public CContentBank
{
  public:
    CContentBank_FMOD()
    {
        handle = 0;
    }
    virtual ~CContentBank_FMOD();
    virtual bool Load();
    virtual bool PrecacheGroup(ECBase::ECString *group, bool samplesOnly);
    virtual bool Precache(bool samplesOnly);
    virtual unsigned GetMemoryUsedKB();
    virtual bool GetGroupProperty(ECBase::ECString *group, ECBase::ECString *property, int *value);
    void Unload();

  private:
    FMOD::EventProject *handle; // +0x4C in the Win32 bank
};
} // namespace EclipsePrivate
