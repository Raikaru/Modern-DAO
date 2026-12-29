#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>

namespace dao::port
{
// One submitting thread, a stable list of independent scene tasks, and
// one queue entry per helper. The submitter runs work too. It can withdraw
// entries that the pool has not started, even if all workers are busy.
class SceneBatch
{
    static constexpr unsigned chunk = 4;
    std::atomic<int> next{-1};
    unsigned count = 0;
    unsigned pending = 0;
    bool active = false; // Only read and written by the submitting thread
    std::mutex lock;
    std::condition_variable done;

    template <class Run> void drain(Run run)
    {
        for (;;)
        {
            const int block = next.fetch_sub(1, std::memory_order_relaxed);
            if (block < 0)
                return;
            const unsigned first = unsigned(block) * chunk;
            for (auto i = first + std::min(chunk, count - first); i != first;)
                run(--i);
        }
    }

  public:
    static unsigned helpers(unsigned tasks, unsigned processors)
    {
        // Reserve time for the game and render threads. Small batches cost
        // less to run in place than to wake a pool thread and join it.
        return std::min({4u, tasks / 24, processors > 2 ? processors - 2 : 0u});
    }

    // Post() may run the helper synchronously if its queue is disabled.
    template <class Run, class Post> void submit(unsigned tasks, unsigned processors, Run run, Post post)
    {
        const unsigned n = helpers(tasks, processors);
        if (!n)
        {
            while (tasks)
                run(--tasks);
            return;
        }
        count = tasks;
        pending = n;
        active = true;
        next.store(int((count - 1) / chunk), std::memory_order_relaxed);
        for (unsigned i = 0; i < n; ++i)
            post();
    }

    template <class Run> void help(Run run)
    {
        drain(run);
        std::lock_guard<std::mutex> guard(lock);
        if (--pending == 0)
            done.notify_one();
    }

    template <class Run, class Remove> void join(Run run, Remove remove)
    {
        if (!active)
            return;
        drain(run);
        std::unique_lock<std::mutex> guard(lock);
        if (pending)
        {
            // Do not hold the completion lock while entering the task queue.
            // Its shutdown path can invoke help() while holding the queue lock.
            guard.unlock();
            unsigned withdrawn = 0;
            while (remove())
                ++withdrawn;
            guard.lock();
            pending -= withdrawn;
            done.wait(guard, [this] { return pending == 0; });
        }
        active = false;
    }
};
} // namespace dao::port
