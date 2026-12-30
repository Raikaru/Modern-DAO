#pragma once
#include "location.h"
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
    // Event locations store only XYZ. The event creator supplies the area
    // when scripts read these values back (including projectile impacts).
    std::vector<ScriptVector> vectors;
    // CDataArrays stores flags separately from integer event parameters.
    std::vector<int> flags;
};
struct Signal {
    unsigned source, recipient;
    AreaEvent event;
    float delay{};
};
} // namespace dao::vita::campaign
