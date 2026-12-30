#pragma once

#include "physics.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace dao::vita {
// A local detour belongs to one moving placement, even when several
// creatures share its model. Attack ranges, speed and command timeouts
// remain the responsibility of the campaign's movement controller.
class LocalPath {
    static constexpr unsigned depth = 8;
    std::array<Vec3,depth> corners{};
    Vec3 destination{}, expected{};
    unsigned remaining = 0, lastTick = 0;

    static float distance(Vec3 a, Vec3 b) { return std::hypot(a.x-b.x,a.y-b.y); }

    template<class Sweep>
    static PlayerStep toward(Vec3 a, Vec3 b, float budget, Sweep &sweep)
    {
        const auto d = distance(a,b);
        if (!(d>0)) return {a};
        const auto scale = std::min(budget,d)/d;
        auto result = sweep(a,(b.x-a.x)*scale,(b.y-a.y)*scale);
        // Sliding contact can also push the controller out of a
        // penetration. Do not use that to gain horizontal speed.
        if (result.accepted && distance(result.feet,a)>budget+.0001f) return {a};
        return result;
    }

    // Short, bounded best-first search around a neighbour or corner.
    // Nodes represent actual swept feet. An edge never crosses a wall
    // just because its far endpoint happens to be clear.
    template<class Sweep, class Clear>
    void plan(Vec3 start, Vec3 goal, float stride, Sweep &sweep, Clear &clear)
    {
        struct Node {
            Vec3 feet;
            float gap;
            unsigned parent, steps;
            bool visited;
        };
        std::array<Node,48> nodes;
        const auto initial = distance(start,goal);
        nodes[0] = {start,initial,0,0,false};
        unsigned count = 1, best = 0;
        const float wanted = initial-std::min(initial*.5f,3*stride);
        constexpr float diagonal = .70710678f;
        constexpr float headings[][2] = {
            {1,0},{diagonal,diagonal},{diagonal,-diagonal},{0,1},{0,-1},
            {-diagonal,diagonal},{-diagonal,-diagonal},{-1,0}
        };
        for (unsigned expansion=0; expansion<12 && count<nodes.size() && nodes[best].gap>wanted;
             ++expansion) {
            unsigned from = count;
            float score = 0;
            for (unsigned i=0; i<count; ++i) {
                const auto &n = nodes[i];
                if (n.visited || n.steps==depth) continue;
                const float cost = n.gap+.4f*stride*n.steps;
                if (from==count || cost<score) {
                    from = i;
                    score = cost;
                }
            }
            if (from==count) break;
            auto &base = nodes[from];
            base.visited = true;
            const float dx = (goal.x-base.feet.x)/base.gap;
            const float dy = (goal.y-base.feet.y)/base.gap;
            for (const auto &dir : headings) {
                const auto step = sweep(base.feet,stride*(dir[0]*dx-dir[1]*dy),
                                        stride*(dir[0]*dy+dir[1]*dx));
                const auto p = step.feet;
                if (!step.accepted || distance(base.feet,p)>stride+.0001f ||
                    std::abs(p.z-base.feet.z)>port::physics::stepOffset) continue;
                const auto seen = [&](const Node &n) { return distance(p,n.feet)<stride*.55f; };
                if (std::any_of(nodes.begin(),nodes.begin()+count,seen) || !clear(p)) continue;
                const float gap = distance(p,goal);
                nodes[count] = {p,gap,from,base.steps+1,false};
                if (gap<nodes[best].gap) best = count;
                if (++count==nodes.size() || nodes[best].gap<=wanted) break;
            }
        }
        // Retain a route only if it gets closer to the goal. A closed
        // door or unreachable ledge must not cause endless circling.
        if (initial-nodes[best].gap<stride*.25f) return;
        destination = goal;
        for (unsigned i=best; i; i=nodes[i].parent) corners[remaining++] = nodes[i].feet;
    }

public:
    void reset() { remaining = 0; }

    template<class Sweep, class Clear>
    PlayerStep next(Vec3 start, Vec3 goal, float budget, float radius, unsigned tick,
                    Sweep sweep, Clear clear)
    {
        const auto stride = std::clamp(std::max(2*budget,radius),.3f,.5f);
        if (remaining && (tick-lastTick!=1 || distance(start,expected)>.001f ||
                          std::abs(start.z-expected.z)>.001f || distance(destination,goal)>4*stride ||
                          std::abs(destination.z-goal.z)>port::physics::stepOffset)) reset();
        lastTick = tick;
        const auto follow = [&]() -> std::optional<PlayerStep> {
            while (remaining && distance(start,corners[remaining-1])<.001f) --remaining;
            if (!remaining) return {};
            const auto point = corners[remaining-1];
            const float gap = distance(start,point);
            // Other actors and doors can move after planning. Always
            // sweep the real tick again and discard stale directions.
            const auto step = toward(start,point,budget,sweep);
            if (!step.accepted || gap-distance(step.feet,point)<.5f*std::min(gap,budget) ||
                !clear(step.feet)) {
                reset();
                return {};
            }
            expected = step.feet;
            return step;
        };
        if (auto step=follow()) return *step;
        const auto direct = toward(start,goal,budget,sweep);
        const float gap = distance(start,goal);
        if (direct.accepted && gap-distance(direct.feet,goal)>=.5f*std::min(gap,budget))
            return direct;
        if (gap>0 && budget>0) plan(start,goal,stride,sweep,clear);
        return follow().value_or(direct);
    }
};
} // namespace dao::vita
