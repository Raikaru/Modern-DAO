#pragma once

#include "area.h"
#include "worksheets.h"
#include "world/area.h"

namespace dao::vita::campaign {
struct StageEntry {
    unsigned actor;
    int state, row, stature, effect;
    bool leader, locked;
    int slot{-1};
    std::string animation;
    world::Point feet;
    float yaw{};
    bool placed{}, named{};
};

struct StageCamera {
    world::Point eye, target;
    float fieldOfViewDegrees{};
};

// Character staging is separate from the gameplay area. All poses and
// animation names are owned by the result, so the stage record can be
// evicted before drawing the party.
struct PartyStage {
    unsigned waypoints{}, chosen{};
    std::array<unsigned,4> selected{~0u,~0u,~0u,~0u};
    std::vector<StageEntry> entries;
    StageCamera camera(float aspectRatio) const;
};

PartyStage stageParty(const world::Area &area, const Worksheets &tables, std::string_view picker,
                      const std::vector<PoolMember> &pool, unsigned leader);
} // namespace dao::vita::campaign
