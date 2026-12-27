#pragma once
#include <windows.h>
#include <new>

namespace dao { namespace port { namespace sync {
using Section = CRITICAL_SECTION;
inline void initialize(Section &guard)
{
    if (!::InitializeCriticalSectionAndSpinCount(&guard, 100))
        throw std::bad_alloc();
}
inline void destroy(Section &guard) { ::DeleteCriticalSection(&guard); }
inline bool enter(Section &guard, bool wait)
{
    if (::TryEnterCriticalSection(&guard))
        return true;
    if (!wait)
        return false;
    ::EnterCriticalSection(&guard);
    return true;
}
inline void leave(Section &guard) { ::LeaveCriticalSection(&guard); }

using Event = HANDLE;
inline Event create(bool manual, bool initial) { return ::CreateEventW(nullptr, manual, initial, nullptr); }
inline bool signal(Event e) { return ::SetEvent(e) != FALSE; }
inline bool reset(Event e) { return ::ResetEvent(e) != FALSE; }
inline bool wait(Event e, unsigned ms) { return ::WaitForSingleObject(e, ms) == WAIT_OBJECT_0; }
inline void close(Event e)
{
    if (e)
        ::CloseHandle(e);
}

using Semaphore = HANDLE;
inline Semaphore createSemaphore(int initial, int limit)
{
    if (limit <= 0 || initial < 0 || initial > limit)
        return nullptr;
    return ::CreateSemaphoreW(nullptr, initial, limit, nullptr);
}
inline bool acquire(Semaphore sem, unsigned ms)
{
    return sem && ::WaitForSingleObject(sem, ms) == WAIT_OBJECT_0;
}
inline bool release(Semaphore sem, long count)
{
    return sem && count > 0 && ::ReleaseSemaphore(sem, count, nullptr) != FALSE;
}
inline void closeSemaphore(Semaphore sem)
{
    if (sem)
        ::CloseHandle(sem);
}
}}} // namespace dao::port::sync
