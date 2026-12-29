#pragma once

#include <string>
#include <vector>

namespace dao::vita::campaign {
// Script-visible CGameEffect data. A setter returns a new immutable value
// with the same ID. The host owns application and simulation, so creating
// or comparing a value alone cannot change the state of a world object.
struct ScriptEffect {
    unsigned id{}, creator{~0u};
    int type{}, durationType{}, durationMs{}, elapsedMs{};
    int animation{}, animationPriority{}, flags{}, ability{};
    bool invalid{};
    std::vector<int> integers;
    std::vector<float> floats;
    std::vector<unsigned> objects;
    std::vector<std::string> strings;
};
struct EffectApplication {
    unsigned target;
    ScriptEffect effect;
};
} // namespace dao::vita::campaign
