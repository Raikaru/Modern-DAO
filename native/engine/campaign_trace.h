#pragma once

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

namespace dao::bench
{
// Field order is shared with benchmarks/campaign/update_trace.py.
enum class Stage : unsigned
{
    Other, Game, Detail, Visibility, Animation, Transforms, Physics, RenderWait, Streaming, Render, Count
};

// Exclusive times on the updating thread. A nested phase temporarily takes
// over accounting, and worker threads never contribute to this thread's CPU.
class UpdateTrace
{
    struct Time
    {
        long long wall, cpu;
    };
    static inline thread_local UpdateTrace *current = nullptr;
    static long long ns(clockid_t clock)
    {
        timespec t{};
        clock_gettime(clock, &t);
        return t.tv_sec * 1000000000LL + t.tv_nsec;
    }
    static Time now() { return {ns(CLOCK_MONOTONIC), ns(CLOCK_THREAD_CPUTIME_ID)}; }

    // The kernel counts time eligible to run separately from blocked time.
    // Some hosts restrict this counter. Leave it unknown on those hosts.
    static long long readyTime()
    {
        struct Counter
        {
            int fd = open("/proc/thread-self/schedstat", O_RDONLY | O_CLOEXEC);
            ~Counter() { if (fd >= 0) close(fd); }
        };
        static thread_local Counter counter;
        char line[96];
        const auto n = counter.fd < 0 ? -1 : pread(counter.fd, line, sizeof(line) - 1, 0);
        if (n <= 0)
            return -1;
        line[n] = '\0';
        long long ran, ready;
        return std::sscanf(line, "%lld %lld", &ran, &ready) == 2 ? ready : -1;
    }

    std::array<Time, static_cast<unsigned>(Stage::Count)> times{};
    Time last{};
    long long start = 0, readyStart = -1;
    unsigned long long command = 0;
    long long queued = 0;
    unsigned substeps = 0, swaps = 0;
    Stage stage = Stage::Other;
    static bool enabled()
    {
        static const bool active = [] {
            const char *flag = std::getenv("DAO_TRACE_UPDATES");
            return flag && flag[0] == '1' && flag[1] == '\0';
        }();
        return active;
    }

  public:
    UpdateTrace()
    {
        if (enabled() && !current)
        {
            current = this;
            readyStart = readyTime();
            last = now();
            start = last.wall;
        }
    }
    ~UpdateTrace()
    {
        // An early return on shutdown discards the partial update.
        if (current == this)
            current = nullptr;
    }
    static void steps(unsigned n) { if (current) current->substeps += n; }
    static void swap() { if (current) ++current->swaps; }

    // Use the ring's existing sequence numbers. No extra commands, fields
    // in the packets or synchronization between the two threads.
    static void enqueue(unsigned long long sequence)
    {
        if (!current)
            return;
        if (current->queued)
        {
            current->command = 0; // Multiple presents in one update are ambiguous.
            return;
        }
        current->command = sequence;
        current->queued = ns(CLOCK_MONOTONIC);
    }

    template<class Play> static void present(unsigned long long sequence, unsigned thread, Play play)
    {
        if (!enabled())
            return play();
        const auto first = now();
        play();
        const auto last = now();
        std::fprintf(stderr, "scene present %llu %u %lld %lld %lld %lld\n",
                     sequence, thread, first.wall, last.wall, first.cpu, last.cpu);
    }

    static Stage enter(Stage next)
    {
        if (!current)
            return Stage::Other;
        auto &u = *current;
        const Time t = now();
        const Stage old = u.stage;
        auto &total = u.times[static_cast<unsigned>(old)];
        total.wall += t.wall - u.last.wall;
        total.cpu += t.cpu - u.last.cpu;
        u.last = t;
        u.stage = next;
        return old;
    }

    void finish()
    {
        if (current != this)
            return;
        enter(Stage::Other);
        current = nullptr;
        const auto readyEnd = readyTime();
        const auto wait = readyStart >= 0 && readyEnd >= readyStart ? readyEnd - readyStart : -1;
        // Emit one line after the last timestamp. No formatting or file I/O
        // inside the stages, and no paths, resource names or character data.
        char line[1024];
        int n = std::snprintf(line, sizeof(line), "scene timing %lld %lld %u %u %lld %llu %lld",
                              start, last.wall, substeps, swaps, wait, command, queued);
        for (const auto &t : times)
        {
            if (n < 0 || static_cast<unsigned>(n) >= sizeof(line))
                return;
            const int written = std::snprintf(line + n, sizeof(line) - n, " %lld %lld", t.wall, t.cpu);
            if (written < 0)
                return;
            n += written;
        }
        if (static_cast<unsigned>(n) < sizeof(line))
            std::fprintf(stderr, "%s\n", line);
    }
};

class Phase
{
    Stage saved;

  public:
    explicit Phase(Stage stage) : saved(UpdateTrace::enter(stage)) {}
    ~Phase() { UpdateTrace::enter(saved); }
};
} // namespace dao::bench
