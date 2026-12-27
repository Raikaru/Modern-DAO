#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace dao { namespace port {
// An event is a single bit, not a semaphore. Setting an already-set event
// twice still lets only one auto-reset waiter through.
class Signal
{
    std::mutex mutex;
    std::condition_variable changed;
    const bool manual;
    bool ready;

  public:
    Signal(bool manualReset, bool initial) : manual(manualReset), ready(initial) {}
    bool set()
    {
        std::lock_guard<std::mutex> lock(mutex);
        ready = true;
        if (manual)
            changed.notify_all();
        else
            changed.notify_one();
        return true;
    }
    bool reset()
    {
        std::lock_guard<std::mutex> lock(mutex);
        ready = false;
        return true;
    }
    bool wait(std::uint32_t ms)
    {
        std::unique_lock<std::mutex> lock(mutex);
        const auto signaled = [this] { return ready; };
        if (ms == 0xffffffffu)
            changed.wait(lock, signaled);
        else if (!ready && (!ms || !changed.wait_for(lock, std::chrono::milliseconds(ms), signaled)))
            return false;
        if (!manual)
            ready = false;
        return true;
    }
};
}} // namespace dao::port
