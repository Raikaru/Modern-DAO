#pragma once
#include <memory>
#include <string>
#include <vector>

namespace dao::vita::campaign {
struct ScriptEffect;
struct AreaEvent {
    int type{};                 // ScriptConst::EVENT_TYPE_*
    unsigned creator{~0u};
    std::vector<int> integers;
    unsigned target{~0u};
    std::vector<unsigned> objects;
    std::vector<std::string> strings;
    std::string script;
    // EffectsManager attaches a borrowed pointer to APPLY/REMOVE_EFFECT
    // during dispatch. A portable event owns a stable read-only copy.
    std::shared_ptr<const ScriptEffect> attachedEffect;
    std::vector<float> floats;
};
struct Signal {
    unsigned source, recipient;
    AreaEvent event;
    float delay{};
};
} // namespace dao::vita::campaign
