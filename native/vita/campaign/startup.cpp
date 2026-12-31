#include "startup.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <stdexcept>

namespace dao::vita::campaign {
AreaArrival areaArrival(unsigned player,unsigned area,unsigned controlled,bool fromSave)
{
    using namespace ScriptConst;
    if (player == ~0u || area == ~0u || controlled == ~0u || area == controlled)
        throw std::invalid_argument("Invalid area arrival");
    // CCArea::AddObject uses the controlled object as sender. The three
    // GameModeLoading events use the player as sender. All four retain
    // the controlled creature as creator. No trigger data is attached.
    auto load = [&](int type) -> Signal { return {player,area,{type,controlled}}; };
    return {
        {controlled,area,{EVENT_TYPE_ENTER,controlled}},
        load(fromSave ? EVENT_TYPE_AREALOADSAVE_SPECIAL : EVENT_TYPE_AREALOAD_SPECIAL),
        load(fromSave ? EVENT_TYPE_AREALOADSAVE_PRELOADEXIT : EVENT_TYPE_AREALOAD_PRELOADEXIT),
        load(fromSave ? EVENT_TYPE_AREALOADSAVE_POSTLOADEXIT : EVENT_TYPE_AREALOAD_POSTLOADEXIT)
    };
}

Signal areaDeparture(unsigned area,unsigned controlled)
{
    if (area == ~0u || controlled == ~0u || area == controlled)
        throw std::invalid_argument("Invalid area departure");
    return {controlled,area,{ScriptConst::EVENT_TYPE_EXIT,controlled}};
}

Signal playerEntered(unsigned module, unsigned playerId, unsigned hero)
{
    if (playerId == ~0u || module == ~0u || hero == ~0u || module == hero)
        throw std::invalid_argument("Invalid new player event");
    return {playerId,module,{ScriptConst::EVENT_TYPE_ENTER,hero}};
}

Signal creationEvent(unsigned module, unsigned hero, int type, std::vector<int> integers,
                     std::vector<std::string> strings)
{
    if (module == ~0u || hero == ~0u || hero == module)
        throw std::invalid_argument("Invalid character creation actor");
    // GUICharGen and GUICharGenBase send immediately to the module,
    // carrying the selected creature in object slot zero.
    using namespace ScriptConst;
    unsigned words = 0, texts = 0;
    switch (type) {
    case EVENT_TYPE_CHARGEN_START: case EVENT_TYPE_CHARGEN_SELECT_GENDER:
    case EVENT_TYPE_CHARGEN_SELECT_LEVELUP_CLASS:
        words = 1;
        break;
    case EVENT_TYPE_CHARGEN_SELECT_RACE: case EVENT_TYPE_CHARGEN_SELECT_CLASS:
    case EVENT_TYPE_CHARGEN_SELECT_BACKGROUND: case EVENT_TYPE_CHARGEN_ASSIGN_ATTRIBUTES:
    case EVENT_TYPE_CHARGEN_ASSIGN_ABILITIES: case EVENT_TYPE_CHARGEN_END:
        words = 2;
        break;
    case EVENT_TYPE_CHARGEN_SELECT_SOUNDSET: case EVENT_TYPE_CHARGEN_SELECT_NAME:
        texts = 1;
        break;
    default: throw std::invalid_argument("Unsupported character creation event");
    }
    if (words != integers.size() || texts != strings.size())
        throw std::invalid_argument("Invalid character creation event payload");
    return {module,module,{type,module,std::move(integers),~0u,{hero},std::move(strings)}};
}

Startup startNewGame(const Module &definition, AreaContext context)
{
    return startNewGame(definition,std::move(context),~0u,{});
}

Startup startNewGame(const Module &definition, AreaContext context, unsigned playerId,
                     const std::function<void(AreaContext &)> &bindHero)
{
    if (context.area.id != ~0u || !context.party.empty() || (context.pool && !context.pool->empty()) ||
        !context.selected.empty() ||
        context.hero != ~0u || context.leader != ~0u || context.controlled != ~0u ||
        context.plotSnapshot != ~0u || (context.livePlots && !context.livePlots->values.empty()) ||
        bool(bindHero) != (playerId != ~0u))
        throw std::invalid_argument("Fresh module startup requires an unpopulated world");
    Startup result;
    const std::vector<PoolMember> emptyPool;
    context.pool = &emptyPool;
    context.module = definition.instantiate(context.module.id);
    if (context.hostility) result.hostility = *context.hostility;
    context.hostility = &result.hostility;
    context.livePlots = &result.plots;
    auto receive = [&](const Signal &signal) {
        auto effects = definition.receive(context, signal);
        auto other = [&](const auto &write) { return write.object != context.module.id; };
        if (std::any_of(effects.locals.begin(), effects.locals.end(), other) ||
            std::any_of(effects.strings.begin(), effects.strings.end(), other) ||
            std::any_of(effects.reals.begin(), effects.reals.end(), other) ||
            std::any_of(effects.objectLocals.begin(), effects.objectLocals.end(), other))
            throw UnsupportedScript("Module startup changed another object's locals");
        effects.applyLocals(context.module.id, context.module.locals);
        result.hostility.apply(effects.groupChanges);
        result.plots.apply(effects.plotChanges,context.plots);
        result.minimapLinks.insert(result.minimapLinks.end(), effects.minimapLinks.begin(),
                                   effects.minimapLinks.end());
        if (effects.randomConsumed > context.random.size()) throw std::runtime_error("Random stream exhausted");
        context.random.erase(context.random.begin(), context.random.begin() + effects.randomConsumed);
        result.randomConsumed += effects.randomConsumed;
        result.events.push_back({signal.event.type, std::move(effects)});
    };

    // CCModule::Load schedules load/start before immediately dispatching
    // GETCHARSTAGE. The queued events observe changes by earlier handlers.
    const auto pending = definition.initialEvents(context.module.id, false);
    receive(definition.charStage(context.module.id));
    if (auto &stage = result.events.front().effects.stage) result.stage = *stage;
    // Default resource identifiers from SharedCharacterStage.cpp.
    if (result.stage.area.empty()) result.stage = {"char_stage", "partypicker"};
    for (char &c : result.stage.area) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    if (!world::resourceName(result.stage.area)) throw std::runtime_error("Invalid shared stage resource");
    if (bindHero) {
        const auto moduleId = context.module.id;
        bindHero(context);
        if (context.area.id != ~0u || context.module.id != moduleId || context.plotSnapshot != ~0u ||
            context.hero == ~0u || context.hero == moduleId || context.party.empty() ||
            context.party.front().id != context.hero)
            throw std::invalid_argument("Invalid initial hero binding");
        context.hostility = &result.hostility;
        context.livePlots = &result.plots;
    }
    for (const auto &signal : pending) receive(signal);
    if (bindHero) receive(playerEntered(context.module.id,playerId,context.hero));
    result.module = std::move(context.module);
    return result;
}

world::Bytes exploredMap(std::string_view area, std::size_t bytes, const std::vector<MinimapLink> &links,
                         const std::function<world::Bytes(std::string_view)> &read)
{
    world::Bytes result(bytes);
    auto merge = [&](std::string_view name) {
        const auto saved = read(name);
        if (saved.size() == result.size())
            for (size_t i = 0; i < saved.size(); ++i) result[i] |= saved[i];
    };
    merge(area);
    for (auto &link : links) {
        if (world::equal(link.first, area)) merge(link.second);
        else if (world::equal(link.second, area)) merge(link.first);
    }
    return result;
}
} // namespace dao::vita::campaign
