#pragma once

#include "../GAllocator.h"

namespace GUI
{
class ScaleformMemoryAllocator : public GAllocator
{
  public:
    virtual void *Alloc(UPInt size) override;
    virtual void Free(void *block) override;
    virtual void *Realloc(void *memory,
                          UPInt size) override; // slot 3: 0x008192C0, folded with
                                              // Physics::PhysicsAllocator::realloc
    virtual void *AllocAligned(UPInt size, UPInt align, UPInt extra) override;
    virtual void FreeAligned(void *block) override; // the body of Free (0x00510F00 serves both slots)
};
} // namespace GUI
