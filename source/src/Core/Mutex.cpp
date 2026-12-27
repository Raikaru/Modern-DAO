#if defined(_WIN32) && !defined(DAO_STANDALONE_CORE)
#include "PCH/CorePCH.h"
#endif
#include "Multithreading/Mutex.h"

// FUNCTION: 0x004CB280
Multithreading::Mutex::Mutex(bool recursive, int)
{
    ::dao::port::sync::initialize(criticalSection);
    this->recursive = recursive;
    lockCount = 0;
}

// FUNCTION: 0x004CB2B0
bool Multithreading::Mutex::Lock(int timeout)
{
    // The original API treats every timeout other than -1 as a try-lock.
    if (!::dao::port::sync::enter(criticalSection, timeout == -1))
        return false;
    if (!recursive && lockCount)
    {
        ::dao::port::sync::leave(criticalSection);
        return false;
    }
    ++lockCount;
    return true;
}

// FUNCTION: 0x004CB300
bool Multithreading::Mutex::Unlock()
{
    lockCount = lockCount - 1;
    ::dao::port::sync::leave(criticalSection);
    return true;
}

// FUNCTION: 0x004CB310
Multithreading::Mutex::~Mutex()
{
    while (lockCount > 0)
    {
        Unlock();
    }
    ::dao::port::sync::destroy(criticalSection);
}

// folded in the exe with Stub::NoOp_4 (0x00455850)
void Multithreading::Mutex::SetLockLevel(int)
{
}
