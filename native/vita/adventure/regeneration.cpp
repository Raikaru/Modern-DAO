#include "session.h"
#include "campaign/regeneration.h"
#include "Game/ScriptConstants.h"

namespace dao::vita::adventure {
void Session::advanceRegeneration()
{
    if (replayingLegacyTick || !current || busy() || paused() || !statistics || !files.tables) return;
    try {
        std::vector<unsigned> due;
        const auto elapsed=ticks%3==0 ? 34u : 33u;
        const auto &state=states.at(name());
        auto advance=[&](unsigned id) {
            const auto *items=equipmentFor(id);
            if (!items) return;
            const auto &holder=items->holders.at(id);
            if (holder.statue || holder.combatantType!=ScriptConst::CREATURE_TYPE_COMBATANT ||
                !holder.plotObject.has_value()) return;
            // A legacy item-only save lacks the creature's underlying
            // regeneration inputs. Never infer its rate or its current HP.
            const auto *source=actor(id);
            if (!source || (source->saved.empty() && !statistics->templateIds().count(id))) return;
            const auto *attack=combat.find(id);
            const bool fighting=attack && attack->combatState==1;
            if (campaign::regenerationPulses(regenerationMs[id],elapsed,fighting)) due.push_back(id);
        };
        for (unsigned i=1;i<active.objects.size();++i) {
            const auto &object=active.objects[i];
            if (object.type!=world::Type::creature || !object.active || partyPlacements.count(i)) continue;
            advance(state.ids.at(object.record));
        }
        for (const auto &member : files.party.party)
            if (member.active) advance(member.id);
        if (due.empty()) return;
        auto changes=files.rules.scripts.regenerate(context(leaderId()),due);
        if (!changes.propertyChanges.empty()) dispatch(world::unknown,std::move(changes));
    } catch (const std::runtime_error &error) {
        failure=error.what();
        ++totals.eventErrors;
        say("CAMPAIGN REGENERATION UNAVAILABLE");
    }
}
} // namespace dao::vita::adventure
