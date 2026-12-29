#pragma once

#include "module.h"

namespace dao::vita::campaign {
struct StartupEvent {
    int type;
    AreaEffects effects;
};
struct Startup {
    ScriptObject module;
    Hostility hostility;
    std::vector<MinimapLink> minimapLinks;
    StageSelection stage;
    unsigned randomConsumed{};
    std::vector<StartupEvent> events;
};

// Build a fresh campaign before spawning an area or party. Supply a unique
// module ID and the host's resolvers in context. The result contains the
// updated module locals, groups, minimap links and selected stage. Effects
// are also retained in dispatch order for the scheduler and renderer.
Startup startNewGame(const Module &definition, AreaContext context);

// CCArea restores the area's own exploration, then combines only directly
// linked saved maps whose byte counts match. The reader returns an empty
// vector for a missing save entry.
world::Bytes exploredMap(std::string_view area, std::size_t bytes,
                         const std::vector<MinimapLink> &links,
                         const std::function<world::Bytes(std::string_view)> &read);
} // namespace dao::vita::campaign
