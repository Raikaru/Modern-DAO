#pragma once

// Included only in the diagnostic Linux build. Take monotonic stamps in
// the same clock domain as campaign_trace.h. No raw object identifiers.
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace dao::collision::diagnostic {

class StepTrace {
    static bool enabled()
    {
        static const bool on = [] {
            const char *flag = std::getenv("DAO_TRACE_BOX3D");
            return flag && flag[0] == '1' && !flag[1];
        }();
        return on;
    }

    static long long now()
    {
        timespec t{};
        clock_gettime(CLOCK_MONOTONIC, &t);
        return 1000000000LL * t.tv_sec + t.tv_nsec;
    }

    long long last = enabled() ? now() : 0;

public:
    const long long start = last;
    explicit operator bool() const { return start != 0; }
    long long elapsed()
    {
        if (!start) return 0;
        const auto previous = last;
        last = now();
        return last - previous;
    }
};
} // namespace dao::collision::diagnostic
