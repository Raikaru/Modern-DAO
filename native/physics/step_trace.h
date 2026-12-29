#pragma once

// Included only in the diagnostic Linux build. Take monotonic stamps in
// the same clock domain as campaign_trace.h. No raw object identifiers.
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace dao::collision::diagnostic {

class StepTrace {
    static bool enabled(const char *name)
    {
        const auto *flag = std::getenv(name);
        return flag && flag[0] == '1' && !flag[1];
    }

    static long long now()
    {
        timespec t{};
        clock_gettime(CLOCK_MONOTONIC, &t);
        return 1000000000LL * t.tv_sec + t.tv_nsec;
    }

    static long long begin()
    {
        static const bool on = enabled("DAO_TRACE_BOX3D");
        return on ? now() : 0;
    }

    long long last = begin();

public:
    const long long start = last;
    explicit operator bool() const { return start != 0; }
    // Sampling the calling thread is independent of the monotonic game
    // clock. Ordinary traces do not pay for the four additional readings.
    long long threadTime() const
    {
        if (!start) return -1;
        static const bool on = enabled("DAO_TRACE_BOX3D_CPU");
        if (!on) return -1;
        timespec t{};
        if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t)) return -1;
        return 1000000000LL * t.tv_sec + t.tv_nsec;
    }

    long long elapsed()
    {
        if (!start) return 0;
        const auto previous = last;
        last = now();
        return last - previous;
    }
};
} // namespace dao::collision::diagnostic
