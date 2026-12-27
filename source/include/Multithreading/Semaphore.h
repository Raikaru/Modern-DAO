#pragma once

#include "Port/Sync.h"

namespace Multithreading
{
class Semaphore
{
  public:
    Semaphore(int initial, int maximum); // 0x004E64D0
    bool Wait(unsigned int timeout);
    bool Release(long count);
    ~Semaphore();
    ::dao::port::sync::Semaphore handle;
};
} // namespace Multithreading
