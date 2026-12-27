#pragma once

#include <chrono>
#include <cstdint>
#include <thread>

namespace dao { namespace port {
// The legacy game stores millisecond deadlines in 32 bits. Unsigned
// subtraction accounts for a single wrap on 32-bit and 64-bit hosts.
using Tick = std::uint32_t;

constexpr Tick elapsed(Tick now, Tick start) noexcept
{
    return now - start;
}

struct SteadyTime
{
    static std::int64_t microseconds() noexcept
    {
        using namespace std::chrono;
        return duration_cast<std::chrono::microseconds>(steady_clock::now().time_since_epoch()).count();
    }

    static bool counter(std::uint64_t &value) noexcept
    {
        value = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        return true;
    }

    static Tick ticks() noexcept
    {
        return static_cast<Tick>(microseconds() / 1000);
    }

    static void yield() noexcept
    {
        std::this_thread::yield();
    }

    static void delay(Tick ms)
    {
        if (ms == 0)
            yield();
        else
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }
};
}} // namespace dao::port
