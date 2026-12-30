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
    PlotState plots;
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

// The loading controller creates the party and default_player after
// synchronous GETCHARSTAGE but before it drains LOAD, START and ENTER.
// Bind a host-owned actor and inventory to the temporary context here.
Startup startNewGame(const Module &definition, AreaContext context, unsigned playerId,
                     const std::function<void(AreaContext &)> &bindHero);
Signal playerEntered(unsigned module, unsigned playerId, unsigned hero);
Signal creationEvent(unsigned module, unsigned hero, int type,
                     std::vector<int> integers = {}, std::vector<std::string> strings = {});

// The placement ENTER is queued. SPECIAL is synchronous. Queue preExit
// before the first drain, update the objects and drain again. Send
// postExit once the room and travel loaders are ready.
struct AreaArrival {
    Signal enter, special, preExit, postExit;
};
AreaArrival areaArrival(unsigned player, unsigned area, unsigned controlled, bool fromSave = false);
// Only fired for the living controlled actor leaving an enabled area.
Signal areaDeparture(unsigned area, unsigned controlled);

// CCArea restores the area's own exploration, then combines only directly
// linked saved maps whose byte counts match. The reader returns an empty
// vector for a missing save entry.
world::Bytes exploredMap(std::string_view area, std::size_t bytes,
                         const std::vector<MinimapLink> &links,
                         const std::function<world::Bytes(std::string_view)> &read);
} // namespace dao::vita::campaign
