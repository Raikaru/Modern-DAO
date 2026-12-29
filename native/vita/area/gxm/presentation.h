#pragma once

#include "../renderer.h"

#include <array>
#include <atomic>

namespace dao::vita::gxm {
// Constrain the CPU to two fenced copies of mutable geometry and textures.
// A third *display* buffer lets the GPU start filling the next frame while
// one buffer is being scanned out and one is awaiting the next flip. The
// display queue still admits only one pending swap. Commit both indices
// together after a successful enqueue, never on a failed or retried draw.
template<unsigned Count>
class FrameSlots {
public:
    static_assert(Count == 2 || Count == 3);
    unsigned staging() const { return slot; }
    unsigned previous() const { return front; }
    unsigned next() const { return front + 1 == Count ? 0 : front + 1; }
    void advance()
    {
        front = next();
        slot ^= 1;
    }
private:
    unsigned front = 0, slot = 1;
};

// The CPU wakes every other vblank, but work before display varies. A fast
// callback after a slower one can otherwise replace a frame after one refresh
// and leave the next one visible for three. Rebase on the last actual flip.
// NEXTFRAME already supplies the final refresh, so at most one is held here.
class DisplayCadence {
public:
    bool hold(bool paced, std::uint32_t now) const {
        return paced && previousPaced && now == lastFlip;
    }
    void record(bool paced, std::uint32_t vcount) {
        previousPaced = paced;
        lastFlip = vcount;
    }
private:
    bool previousPaced = false;
    std::uint32_t lastFlip = 0;
};

// The render thread creates tickets and polls. The single GXM display
// callback thread completes them in display order. No callback allocates,
// locks, or waits for a consumer to make room.
class PresentationQueue {
public:
    struct Ticket {
        std::uint64_t serial = 0, submitted = 0;
        std::uint32_t series = 0;
        bool paced = false;
    };

    void track(bool on)
    {
        enabled = on;
        if (!on) return; // Previously queued frames may still be polled.
        if (++series == 0) ++series;
        read.store(written.load(std::memory_order_acquire), std::memory_order_release);
    }

    bool tracking() const { return enabled; }

    Ticket ticket(std::uint64_t serial, std::uint64_t submitted) const
    {
        return enabled ? Ticket{serial, submitted, series} : Ticket{};
    }

    bool poll(Presentation &sample)
    {
        auto first = read.load(std::memory_order_relaxed);
        const auto end = written.load(std::memory_order_acquire);
        while (first != end) {
            const auto entry = entries[first % capacity];
            read.store(++first, std::memory_order_release);
            // A callback from a previous tracking period can finish after
            // a restart. Its timestamps must not enter the new series.
            if (entry.series != series) continue;
            sample = entry.value;
            return true;
        }
        return false;
    }

    void complete(Ticket t, std::uint64_t ready, std::uint64_t presented, std::uint32_t vcount)
    {
        if (!t.series) return;
        const bool first = previousSeries != t.series;
        if (first) dropped = 0;
        const auto interval = first ? 0 : presented - previousTime;
        const auto pulses = first ? 0 : refreshDelta(vcount,previousCount);
        previousTime = presented;
        previousCount = vcount;
        previousSeries = t.series;

        const auto next = written.load(std::memory_order_relaxed);
        if (next - read.load(std::memory_order_acquire) == capacity) {
            ++dropped;
            return;
        }
        auto &entry = entries[next % capacity];
        entry.series = t.series;
        entry.value = {t.serial, ready - t.submitted, presented - t.submitted, interval, pulses, dropped};
        dropped = 0;
        written.store(next + 1, std::memory_order_release);
    }

private:
    static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
    static constexpr unsigned capacity = 256;
    struct Record {
        Presentation value;
        std::uint32_t series;
    };
    std::array<Record, capacity> entries{};
    std::atomic<std::uint32_t> read{0}, written{0};

    // Only the consumer changes these.
    std::uint32_t series = 0;
    bool enabled = false;

    // Only the producer changes these, even when a new series starts.
    std::uint64_t previousTime = 0;
    std::uint32_t previousCount = 0, previousSeries = 0, dropped = 0;
};
} // namespace dao::vita::gxm
