#include "session.h"
#include "campaign/loot.h"
#include "Game/ScriptConstants.h"

#include <algorithm>

namespace dao::vita::adventure {
void Session::applyDeath(const campaign::AreaEffects &effects)
{
    if (effects.capturedOnDeath) deathCaptured=*effects.capturedOnDeath;
    if (effects.deathHint) deathHintRef=*effects.deathHint;
    for (const auto &removed : effects.removals)
        if (removed.revival) refreshDeathController(removed.owner);
}

void Session::refreshDeathController(unsigned id)
{
    if (!current || !files.effects || !files.tables) return;
    auto actor=animationActor(id);
    if (!actor) {
        // An inactive placement can be re-enabled on this visit.
        const auto resident=positionModel(id);
        if (resident==world::unknown) return;
        actor=MotionActor::resident(resident);
    }
    // ExecuteEffect marks engine flag 3 when the death event is due.
    // Preserve collision throughout the reaction, even at zero health.
    // CCCreature::GetDecayBehaviour keeps a controller for mode 2.
    const auto *effect=files.effects->topAnimation(id);
    const bool completed=effect && effect->durationType==ScriptConst::EFFECT_DURATION_TYPE_DEATH &&
                         effect->engine && effect->engine->flag(3);
    const bool release=completed && files.tables->number(2,int(appearanceOf(id)),0x98bfb469).value_or(0)!=2;
    current->setControllerReleased(*actor,release);
}

std::optional<float> Session::currentHealth(const campaign::AreaContext &read,unsigned id) const
{
    const int hp=ScriptConst::PROPERTY_DEPLETABLE_HEALTH;
    if (statistics) {
        try {
            return statistics->get(read,{},id,hp,ScriptConst::PROPERTY_VALUE_CURRENT);
        } catch (const campaign::UnsupportedScript &) {
            // Legacy DVI records can expose current HP without stat inputs.
        }
    }
    if (const auto *source=actor(id)) {
        for (const auto &p : source->properties) if (p.id==hp) return p.current;
        for (const auto &r : source->saved)
            if (r.list==campaign::SavedStat::List::ordinary && r.id==unsigned(hp) && r.current)
                return *r.current;
    }
    return {};
}

std::optional<float> Session::health(unsigned id) const
{
    campaign::AreaContext read;
    read.savedActor=[this](unsigned actorId) { return actor(actorId); };
    return currentHealth(read,id);
}

std::optional<float> Session::experience(unsigned id) const
{
    if (!statistics || !actor(id)) return {};
    campaign::AreaContext read;
    read.savedActor=[this](unsigned actorId) { return actor(actorId); };
    try {
        return statistics->get(read,{},id,ScriptConst::PROPERTY_SIMPLE_EXPERIENCE,
                               ScriptConst::PROPERTY_VALUE_BASE);
    } catch (const campaign::UnsupportedScript &) {
        return {};
    }
}

bool Session::incapacitated(unsigned id) const
{
    // A scripted fatality can start before the command's health write.
    // A sleeping actor or a creature merely posing as dead is distinct.
    if (files.effects) {
        auto row=files.effects->byOwner.find(id);
        if (row!=files.effects->byOwner.end())
            for (const auto &effect : row->second)
                if (!effect.invalid && effect.type==7 &&
                    effect.durationType==ScriptConst::EFFECT_DURATION_TYPE_DEATH) return true;
    }
    const auto hp=health(id);
    return hp && *hp<1.f;
}

std::optional<Vec3> Session::lootPosition(unsigned index) const
{
    if (!current || index>=active.objects.size()) return {};
    const auto &object=active.objects[index];
    if (object.type!=world::Type::creature) return {};
    const auto &state=states.at(name());
    if (state.bodyBags.empty()) return {};
    const auto owner=state.ids.find(object.record);
    if (owner==state.ids.end()) return {};
    const auto bag=state.bodyBags.find(owner->second);
    if (bag==state.bodyBags.end() || bag->second.area!=state.id) return {};
    const auto &p=bag->second.position;
    return Vec3{p.x,p.y,p.z};
}

bool Session::takeLoot(unsigned index)
{
    auto &state=states.at(name());
    const auto id=state.ids.at(active.objects.at(index).record);
    const auto receiver=controlled();
    if (!inventory() || receiver==world::unknown || incapacitated(receiver)) return false;
    auto &party=files.saved && files.saved->inventory ? *files.saved->inventory : *files.createdInventory;
    auto *source=party.holders.count(id) ? &party : (state.equipment ? &*state.equipment : nullptr);
    if (!source || !party.holders.count(receiver))
        throw campaign::UnsupportedScript("Missing body bag inventory");
    const auto &disabled=party.holders.at(receiver).disabledEvents;
    const int added=ScriptConst::EVENT_TYPE_INVENTORY_ADDED;
    const bool notify=std::find(disabled.begin(),disabled.end(),added)==disabled.end();
    const auto capacity=notify ? 4096-std::min<std::size_t>(posted.size(),4096) : 4096;
    const auto drops=campaign::takeDrops(*source,id,party,files.party.money,capacity);
    for (const auto &move : drops.moves) {
        // A new party object keeps the local variables and ID of its
        // original area item. Merged stacks keep the party object's ID.
        if (!move.remainder && move.source!=move.destination) {
            tags.remove(move.tag,move.source);
            persistent.erase(move.source);
            liveObjects.erase(move.source);
            state.locals.erase(move.source);
        } else if (move.source==move.destination && source!=&party) {
            auto &object=persistent[move.source];
            object.id=move.source;
            object.type=ScriptConst::OBJECT_TYPE_ITEM;
            object.active=true;
            object.tag=move.tag;
            if (auto it=liveObjects.find(move.source);it!=liveObjects.end()) {
                object.locals=std::move(it->second.locals);
                liveObjects.erase(it);
            } else if (auto it=state.locals.find(move.source);it!=state.locals.end()) {
                object.locals=std::move(it->second);
            }
            state.locals.erase(move.source);
        }
        if (notify && move.destination!=world::unknown) {
            campaign::AreaEvent event;
            event.type=added;
            event.creator=event.target=receiver;
            event.integers={0};
            event.objects={move.destination};
            posted.emplace(ticks+1,campaign::Signal{receiver,receiver,std::move(event),0});
        }
    }
    if (drops.depleted()) {
        state.bodyBags.erase(id);
        source->holders.at(id).bodyBagId=world::unknown;
    }
    if (drops.changed()) refreshMenu();
    say(drops.full ? "BACKPACK FULL" : drops.unsupported ? "SOME ITEMS UNAVAILABLE" :
        drops.changed() ? "LOOT COLLECTED" : "NOTHING TO COLLECT");
    return drops.changed();
}
} // namespace dao::vita::adventure
