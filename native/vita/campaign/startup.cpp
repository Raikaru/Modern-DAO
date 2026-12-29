#include "startup.h"

#include <algorithm>
#include <stdexcept>

namespace dao::vita::campaign {
Startup startNewGame(const Module &definition, AreaContext context)
{
    if (context.area.id != ~0u || !context.party.empty() || (context.pool && !context.pool->empty()) ||
        !context.selected.empty() ||
        context.hero != ~0u || context.leader != ~0u || context.controlled != ~0u ||
        context.plotSnapshot != ~0u)
        throw std::invalid_argument("Fresh module startup requires an unpopulated world");
    Startup result;
    const std::vector<PoolMember> emptyPool;
    context.pool = &emptyPool;
    context.module = definition.instantiate(context.module.id);
    if (context.hostility) result.hostility = *context.hostility;
    context.hostility = &result.hostility;
    auto receive = [&](const Signal &signal) {
        auto effects = definition.receive(context, signal);
        auto other = [&](const auto &write) { return write.object != context.module.id; };
        if (std::any_of(effects.locals.begin(), effects.locals.end(), other) ||
            std::any_of(effects.strings.begin(), effects.strings.end(), other))
            throw UnsupportedScript("Module startup changed another object's locals");
        effects.applyLocals(context.module.id, context.module.locals);
        result.hostility.apply(effects.groupChanges);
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
    for (auto &signal : pending) receive(signal);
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
