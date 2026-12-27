#pragma once
#include "Port/Signal.h"

namespace dao { namespace port { namespace sync {
using Section = std::recursive_mutex;
inline void initialize(Section &) {}
inline void destroy(Section &) {}
inline bool enter(Section &guard, bool wait)
{
    if (!wait)
        return guard.try_lock();
    guard.lock();
    return true;
}
inline void leave(Section &guard) { guard.unlock(); }

using Event = Signal *;
inline Event create(bool manual, bool initial) { return new Signal(manual, initial); }
inline bool signal(Event e) { return e && e->set(); }
inline bool reset(Event e) { return e && e->reset(); }
inline bool wait(Event e, unsigned ms) { return e && e->wait(ms); }
inline void close(Event e) { delete e; }

// Unlike an auto-reset event, a semaphore retains each successful release.
// Reject the entire operation on overflow, even when some capacity remains.
class CountingSemaphore
{
    std::mutex mutex;
    std::condition_variable changed;
    int available;
    const int capacity;

  public:
    CountingSemaphore(int initial, int limit) : available(initial), capacity(limit) {}

    bool take(unsigned ms)
    {
        std::unique_lock<std::mutex> lock(mutex);
        const auto ready = [this] { return available > 0; };
        if (ms == 0xffffffffu)
            changed.wait(lock, ready);
        else if (!ready() && (!ms || !changed.wait_for(lock, std::chrono::milliseconds(ms), ready)))
            return false;
        --available;
        return true;
    }

    bool give(long count)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (count <= 0 || count > capacity - available)
                return false;
            available += static_cast<int>(count);
        }
        if (count == 1)
            changed.notify_one();
        else
            changed.notify_all();
        return true;
    }
};
using Semaphore = CountingSemaphore *;
inline Semaphore createSemaphore(int initial, int limit)
{
    if (limit <= 0 || initial < 0 || initial > limit)
        return nullptr;
    return new CountingSemaphore(initial, limit);
}
inline bool acquire(Semaphore sem, unsigned ms) { return sem && sem->take(ms); }
inline bool release(Semaphore sem, long count) { return sem && sem->give(count); }
inline void closeSemaphore(Semaphore sem) { delete sem; }
}}} // namespace dao::port::sync
