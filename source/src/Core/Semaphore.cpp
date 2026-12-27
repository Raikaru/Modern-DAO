#include "PCH/CorePCH.h"
#include "Multithreading/TaskQueue.h"
#include "Port/Sync.h"

// FUNCTION: 0x004E64D0
Multithreading::Semaphore::Semaphore(int initial, int maximum)
{
    handle = ::dao::port::sync::createSemaphore(initial, maximum);
}

// FUNCTION: 0x004E64F0
Multithreading::Semaphore::~Semaphore()
{
    ::dao::port::sync::closeSemaphore(handle);
}

// FUNCTION: 0x004E6500
bool Multithreading::Semaphore::Wait(unsigned int timeout)
{
    return ::dao::port::sync::acquire(handle, timeout);
}

// FUNCTION: 0x004E6530
bool Multithreading::Semaphore::Release(long count)
{
    return ::dao::port::sync::release(handle, count);
}
