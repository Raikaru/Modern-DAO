#pragma once

#include "pace.h"

#include <algorithm>
#include <stdexcept>

namespace dao::vita::pace::detail {
struct Point {
    std::uint64_t serial = 0, process = 0;
    Presentation display;
    bool received = false;
};

struct Cadence {
    Distribution process{}, displayed{}, ready{};
    std::uint64_t presentations = 0, intervals = 0, dropped = 0;
    std::uint64_t presented = 0, vblanks = 0, lost = 0;
    bool complete = false;
};

// Storage is allocated before the warm-up. The display queue runs behind
// the render thread, so samples can arrive after their block has ended.
class Timeline {
public:
    Timeline() : points(warmupFrames + measuredFrames) {}

    void put(std::uint64_t serial, std::uint64_t process)
    {
        points.at(used++) = {serial, process, {}, false};
    }

    void poll(Renderer &renderer)
    {
        Presentation sample;
        while (renderer.pollPresentation(sample)) {
            const auto end = points.begin() + used;
            auto it = std::lower_bound(points.begin(), end, sample.serial,
                [](const Point &point, std::uint64_t serial) { return point.serial < serial; });
            if (it == end || it->serial != sample.serial || it->received) continue;
            it->display = sample;
            it->received = true;
            ++received;
        }
    }

    bool pending() const { return received && received < used && !points[used - 1].received; }

    Cadence cadence(unsigned first, unsigned count, bool paced) const
    {
        if (!count || first > used || count > used - first)
            throw std::logic_error("Invalid presentation range");
        Cadence c;
        std::vector<std::uint64_t> process, intervals, ready;
        process.reserve(count);
        intervals.reserve(count);
        ready.reserve(count);
        for (auto i = first; i < first + count; ++i) {
            const auto &point = points[i];
            process.push_back(point.process);
            if (!point.received) continue;
            const auto &p = point.display;
            ready.push_back(p.readyUs);
            c.presented += p.presentedUs;
            c.dropped += p.dropped;
            if (!p.intervalUs) continue;
            intervals.push_back(p.intervalUs);
            c.vblanks += p.vblanks;
            const unsigned expected = paced ? 2 : 1;
            if (p.vblanks > expected) c.lost += p.vblanks - expected;
        }
        c.presentations = ready.size();
        c.intervals = intervals.size();
        c.complete = c.presentations == count && c.intervals == count - unsigned(first == 0)
                     && !c.dropped && c.intervals;
        c.process = distribution(std::move(process));
        if (c.presentations) c.ready = distribution(std::move(ready));
        if (c.intervals) c.displayed = distribution(std::move(intervals));
        return c;
    }

private:
    std::vector<Point> points;
    unsigned used = 0, received = 0;
};
} // namespace dao::vita::pace::detail
