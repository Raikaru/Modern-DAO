#pragma once

#include "pack.h"

namespace dao::vita::convert {
// Plot creatures can begin in the held prone pose and still receive a
// scripted death reaction. Keep its event mapping and the final loop.
inline MotionRequest placedMotions(const MotionRequest &request, bool prone, bool canWake)
{
    if (!prone) return request;
    MotionRequest result;
    if (request.combat) {
        if (canWake) {
            // The base palette holds dieloop. After the script removes
            // simulated death the same rig needs its ordinary idle,
            // locomotion, reactions and weapon-specific attacks.
            result = request;
            result.names.insert(result.names.end(),{"pause","walkf","runf"});
        } else result.animationRows = request.animationRows;
        result.names.insert(result.names.end(),{"die","dieloop"});
    }
    return result;
}

void areaActors(Pack &pack, const data::Installation &game, const std::string &resource,
                const std::vector<std::string> &companionTags, Word count, Word lod, Word maxSize, bool optional,
                bool includeInactive, Word extraInstances = 0, Word poseFps = 30);
} // namespace dao::vita::convert
