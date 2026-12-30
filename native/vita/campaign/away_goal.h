#pragma once
#include "location.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace dao::vita::campaign {
struct AwayPoint {
    float height;
    bool unoccupied;
};

// CSSubActionHandler::ChooseAwayGoal. The host checks static clearance,
// direct travel and occupant counters for each candidate. Retain the
// first reachable point as a fallback only when all such points are busy.
template<class Probe>
std::optional<ScriptVector> chooseAwayGoal(ScriptVector feet,ScriptVector target,float distance,
                                            float personalSpace,unsigned &seed,Probe probe)
{
    if (!std::isfinite(distance) || !distance || !(personalSpace>=0)) return {};
    auto random = [&] {
        seed = seed*0x343fdu + 0x269ec3u;
        return int(seed>>16 & 0x7fff);
    };
    const ScriptVector away{feet.x-target.x,feet.y-target.y,0};
    const int base = away.x*away.x+away.y*away.y > 1.e-6f ? 0 : random()%720-360;
    const auto unit = away.normalized();
    const double circumference = distance*1.26f;
    const auto step = int(std::clamp(personalSpace*360./circumference,10.,90.));
    std::optional<ScriptVector> best;
    auto tryAngle = [&](int angle) {
        const float radians = float((base+angle)*.017453279346227646);
        const auto c = std::cos(radians), s = std::sin(radians);
        const auto x = target.x+(unit.x*c-unit.y*s)*distance;
        const auto y = target.y+(unit.y*c+unit.x*s)*distance;
        const auto point = probe(x,y);
        if (!point) return false;
        if (!best || point->unoccupied) best = ScriptVector{x,y,point->height};
        return point->unoccupied;
    };
    for (int angle=random()%20-10;angle<=170;angle+=step)
        if (tryAngle(angle) || (angle>5 && tryAngle(-angle))) break;
    return best;
}
} // namespace dao::vita::campaign
