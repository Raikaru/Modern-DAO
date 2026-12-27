#pragma once
#include "Port/Signal.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <new>
#include <system_error>
#include <thread>

namespace dao { namespace port { namespace threads {
using Id = std::uint32_t;
// Logical process-local IDs. Zero is invalid, and all bits set means the caller.
inline Id current()
{
    static std::atomic<Id> counter{1};
    static thread_local const Id id = [] {
        Id value;
        do { value = counter.fetch_add(1, std::memory_order_relaxed); }
        while (!value || value == 0xffffffffu);
        return value;
    }();
    return id;
}

// Thread names are debugger hints. Standard C++ has no debugger naming API.
inline void describe(Id, const char *) {}

namespace detail {
enum class Phase { Suspended, Running, Cancelled };
struct State
{
    explicit State(bool suspended)
        : phase(suspended ? Phase::Suspended : Phase::Running), gate(true, !suspended) {}
    std::atomic<Phase> phase;
    Signal gate;
    Signal identified{true, false};
    Signal finished{true, false};
    Id id = 0;
};

struct Worker
{
    std::shared_ptr<State> state;
    std::thread native;
};
}
using Handle = detail::Worker *;

template <int (*Run)(void *)>
Handle start(void *context, bool suspended, Id &id)
{
    id = 0;
    try
    {
        auto state = std::make_shared<detail::State>(suspended);
        std::unique_ptr<detail::Worker> worker(new detail::Worker);
        worker->state = state;
        worker->native = std::thread([state, context] {
            state->id = current();
            state->identified.set();
            state->gate.wait(0xffffffffu);
            if (state->phase.load() == detail::Phase::Running)
                Run(context);
            state->finished.set();
        });
        state->identified.wait(0xffffffffu);
        id = state->id;
        return worker.release();
    }
    catch (const std::system_error &) { return nullptr; }
    catch (const std::bad_alloc &) { return nullptr; }
}

inline bool resume(Handle worker)
{
    if (!worker)
        return false;
    auto &state = *worker->state;
    auto expected = detail::Phase::Suspended;
    if (state.phase.compare_exchange_strong(expected, detail::Phase::Running))
        return state.gate.set();
    return expected == detail::Phase::Running;
}

inline bool wait(Handle worker, unsigned ms)
{
    return worker && worker->state->finished.wait(ms);
}

// The owner must outlive the entry point, as it does for a native thread.
// Never run a suspended callback after its owner has released the handle.
inline void close(Handle worker)
{
    if (!worker)
        return;
    auto expected = detail::Phase::Suspended;
    if (worker->state->phase.compare_exchange_strong(expected, detail::Phase::Cancelled))
        worker->state->gate.set();
    if (worker->native.get_id() == std::this_thread::get_id())
        worker->native.detach();
    else
        worker->native.join();
    delete worker;
}

inline unsigned availableProcessors()
{
    const auto count = std::thread::hardware_concurrency();
    return count ? count : 1;
}
// Scheduling policy stays with the platform. The engine still creates one worker.
inline void pinSingleProcessor() {}
}}} // namespace dao::port::threads
