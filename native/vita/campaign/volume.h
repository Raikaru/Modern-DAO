#pragma once
#include "area.h"

namespace dao::vita::campaign {
// A runtime CCAreaOfEffectObject. The originating effect belongs to the
// area for a fixed location or to the object carrying a moving volume.
struct AbilityVolume {
    ScriptObject object;
    unsigned effect{}, holder{}, creator{~0u};
    int row{}, ability{};
    std::string handler;
    ScriptLocation at;
    float radius{}, width{}, length{};
    bool rectangular{}, initial{true};
    std::vector<unsigned> members;

    static AbilityVolume create(const EffectApplication &,const AreaContext &);
    bool live(const ActiveEffects &) const;
    bool contains(ScriptVector point) const;
    // Visits are in the area's original X order. Changes in membership
    // raise edge-triggered notifications before the one initial heartbeat.
    std::vector<AreaEvent> update(ScriptLocation destination,
                                  const std::vector<std::pair<unsigned,ScriptVector>> &actors);
};

bool intersectsShape(const ScriptLocation &,int shape,float angleOrRadius,float reach,
                     ScriptVector point,float personalSpace);
} // namespace dao::vita::campaign
