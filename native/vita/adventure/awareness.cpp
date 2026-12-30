#include "session.h"
#include "campaign/perception.h"
#include "Game/ScriptConstants.h"

namespace dao::vita::adventure {
void Session::spawnAreaCreatures()
{
    // SetLocation queues SPAWN on the first placement in an area, even
    // for inactive residents. Imported actors have already run it on PC.
    // Older packs lack the actor rules required for the full lifecycle.
    if (!files.templates || !files.rules.perception || !placedInventory()) return;
    auto &state=states.at(name());
    const auto ctx=context(leaderId());
    for (const auto &o : active.objects) {
        if (o.type!=world::Type::creature) continue;
        const auto id=state.ids.at(o.record);
        if (!placedInventory()->templateActors.count(id) || !spawned.insert(id).second) continue;
        if (auto event=campaign::creatureSpawn(ctx,id)) {
            if (posted.size()>=4096) throw campaign::UnsupportedScript("Campaign event queue full");
            posted.emplace(ticks,std::move(*event));
            ++totals.spawns;
        }
    }
    deliver();
}

void Session::advancePerception()
{
    // Only GameModeExplore and its combat subclass run perception.
    // Legacy conversions do not contain the per-template perception rules.
    if (!files.rules.perception || !placedInventory() || !statistics ||
        (gameMode!=ScriptConst::GM_EXPLORE && gameMode!=ScriptConst::GM_COMBAT)) return;

    try {
        auto &state=states.at(name());
        std::vector<unsigned> ids;
        ids.reserve(placedInventory()->templateActors.size()+files.party.party.size());
        // Preserve area placement order, including slots whose occupants
        // are inactive. Leaving range or deactivation can end a contact.
        for (const auto &o : active.objects) {
            if (o.type!=world::Type::creature) continue;
            const auto id=state.ids.at(o.record);
            if (actor(id)) ids.push_back(id);
        }
        for (const auto &member : files.party.party) ids.push_back(member.id);

        auto sight=[&](unsigned a,unsigned b,campaign::ScriptVector from,campaign::ScriptVector to) {
            auto resident=[&](unsigned id) {
                const auto rig=animationActor(id);
                return rig && rig->role==MotionActor::Role::resident ? rig->index : world::unknown;
            };
            // The VM supplies the raised sight segment and filters room
            // masks. Closed doors and terrain use the live collision world.
            const Vec3 start{from.x,from.y,from.z};
            const Vec3 delta{to.x-from.x,to.y-from.y,to.z-from.z};
            return scene().interactionVisible(start,delta,world::unknown,resident(b),resident(a));
        };
        const auto ctx=context(leaderId());
        const unsigned elapsed=ticks%3==0 ? 34 : 33;
        auto update=campaign::updatePerception(files.rules,ctx,ids,sight,elapsed);
        // A party member recruited in this area can occur in both lists.
        // Stage timers alongside the perception batch so a rejected queue
        // cannot silently consume a return-to-origin event.
        std::map<unsigned,campaign::RoamState> changed;
        auto *party=files.saved && files.saved->inventory ? &*files.saved->inventory :
                    files.createdInventory ? &*files.createdInventory : nullptr;
        auto holder=[&](unsigned id) -> campaign::ItemHolder * {
            if (party && party->holders.count(id)) return &party->holders.at(id);
            auto it=state.equipment->holders.find(id);
            return it==state.equipment->holders.end() ? nullptr : &it->second;
        };
        for (const auto id : ids) {
            auto *h=holder(id);
            if (!h || !h->roam.radius || changed.count(id)) continue;
            const auto *object=ctx.lookupObject(id);
            if (!object || !object->active || !alive(ctx,id).value_or(false)) continue;
            const auto place=location(id);
            if (!place || place->area!=state.id) continue;
            campaign::ItemHolder next;
            next.statue=h->statue;
            next.combatantType=h->combatantType;
            next.roam=h->roam;
            if (auto event=campaign::checkRoamDistance(id,next,place->position,elapsed))
                update.queued.push_back(std::move(*event));
            changed.emplace(id,next.roam);
        }
        if (update.queued.size()+posted.size()>4096)
            throw campaign::UnsupportedScript("Campaign event queue full");
        update.apply(state.perception);
        for (const auto &[id,timer] : changed) holder(id)->roam=timer;
        ++totals.perceptionChecks;
        // Process scripts at the next dispatch boundary, after the entire
        // scan has committed. A handler can then safely change the roster.
        for (auto &entry : update.queued) {
            if (entry.event.type==ScriptConst::EVENT_TYPE_PERCEPTION_APPEAR) ++totals.appearances;
            if (entry.event.type==ScriptConst::EVENT_TYPE_PERCEPTION_DISAPPEAR) ++totals.disappearances;
            posted.emplace(ticks+1,std::move(entry));
        }
    } catch (const std::runtime_error &error) {
        failure=error.what();
        ++totals.eventErrors;
        say("CAMPAIGN PERCEPTION UNAVAILABLE");
    }
}
} // namespace dao::vita::adventure
