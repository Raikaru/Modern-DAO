#include "session.h"
#include "campaign/party.h"
#include "campaign/selection.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace dao::vita::adventure {
const campaign::FollowerApproval *Session::approval(unsigned id) const
{
    // A disabled follower has no entry. An enabled one can be neutral.
    const auto &live=progression.approvalChanges;
    if (auto it=live.find(id);it!=live.end())
        return it->second ? &*it->second : nullptr;
    if (const auto *items=inventory()) {
        const auto it=items->approvals.find(id);
        if (it!=items->approvals.end()) return &it->second;
    }
    return nullptr;
}

bool Session::canSelectParty(unsigned id) const
{
    if (!partySlot(id)) return false;
    if (const auto *items=inventory()) {
        const auto row=items->holders.find(id);
        if (row!=items->holders.end() && !row->second.controllable) return false;
    }
    return !incapacitated(id);
}

void Session::applySelection(std::vector<unsigned> ids,bool direct,bool notify)
{
    const auto previous=controlled();
    const auto leader=files.party.leader!=world::unknown ? files.party.leader : leaderId();
    // TutorialControl receives the selection before CCPlayer is notified.
    constexpr int training=ScriptConst::EVENT_TYPE_TRAINING_FOLLOWER_SELECTED;
    if (direct && ids.front()!=leader && progression.training.accepts(training,0)) {
        campaign::AreaEvent event;
        event.type=training;
        event.target=previous;
        event.integers={progression.training.mode};
        event.script="genev_tutorial";
        actorEvent(previous,std::move(event));
    }
    files.party.controlled=ids.front();
    selection=std::move(ids);
    if (controlled()!=previous) {
        leaderDirection={};
        leaderTurn.reset();
        const auto slot=partySlot(controlled()).value_or(0);
        if (current && slot<current->partySize()) {
            current->focusParty(slot);
            // A selection handoff is not a physical exit or arrival.
            const auto p=current->partyFeet(slot);
            for (auto &zone : zones) {
                const auto &o=active.objects.at(zone.index);
                zone.inside=o.active && p.x>=zone.minX && p.x<=zone.maxX &&
                    p.y>=zone.minY && p.y<=zone.maxY && active.containsXY(o,{p.x,p.y,p.z});
            }
        }
    }
    if (notify) {
        campaign::AreaEvent event;
        event.type=ScriptConst::EVENT_TYPE_ON_SELECT;
        event.creator=event.target=controlled();
        actorEvent(controlled(),std::move(event));
    }
}

bool Session::selectParty(unsigned id,bool add)
{
    if (!current || busy() || !partySlot(id)) return false;
    campaign::PartySelection choice{selection.value_or(std::vector<unsigned>{controlled()})};
    const bool removing=add && std::find(choice.ids.begin(),choice.ids.end(),id)!=choice.ids.end();
    if (!removing && !canSelectParty(id)) return false;
    if (!(add ? choice.toggle(id) : choice.single(id))) return false;
    applySelection(std::move(choice.ids),!add,!add);
    return true;
}

bool Session::cycleParty(int step)
{
    if (!current || busy()) return false;
    campaign::PartySelection choice{selection.value_or(std::vector<unsigned>{controlled()})};
    if (!choice.cycle(files.party.party,step,[this](unsigned id) { return canSelectParty(id); }))
        return false;
    applySelection(std::move(choice.ids),true,false);
    return true;
}

void Session::deselectParty(unsigned id)
{
    campaign::PartySelection choice{selection.value_or(std::vector<unsigned>{controlled()})};
    const bool single=choice.ids.size()==1;
    if (choice.deselect(id,files.party.party,[this](unsigned next) { return canSelectParty(next); }))
        applySelection(std::move(choice.ids),single,false);
}

void Session::checkFollowers(const campaign::AreaEffects &effects) const
{
    if (!effects.partyUpdate && effects.actorUpdates.empty()) return;
    if (!inventory()) throw campaign::UnsupportedScript("Missing follower inventory");
    for (const auto &[id,change] : effects.actorUpdates) {
        if (change.heartbeat && (!actor(id) || !std::isfinite(*change.heartbeat) || *change.heartbeat<0))
            throw campaign::UnsupportedScript("Invalid heartbeat");
    }
    if (!effects.partyUpdate) return;
    const auto &before=files.party.party;
    const auto &after=effects.partyUpdate->active;
    campaign::validatePartyUpdate(effects,files.party,*inventory(),placedInventory());
    const auto fixed=scene().pack().partySize();
    if (after.size()>PartyRoster::capacity || after.size()<fixed || before.size()!=scene().partySize())
        throw campaign::UnsupportedScript("Unsupported party size change");
    for (unsigned slot=0;slot<fixed;++slot)
        if (before[slot].id!=after[slot].id)
            throw campaign::UnsupportedScript("Saved party rig is fixed");
    recruitModels(*effects.partyUpdate);
}

std::vector<unsigned> Session::recruitModels(const campaign::PartyUpdate &next) const
{
    std::vector<unsigned> indices;
    for (auto slot=scene().pack().partySize();slot<next.active.size();++slot) {
        const auto id=next.active[slot].id;
        auto source=world::unknown;
        if (const auto old=partySlot(id)) source=scene().partyResident(*old);
        else if (auto it=instances.find(id);it!=instances.end()) {
            auto model=residents.find(it->second);
            if (model!=residents.end()) source=model->second;
        }
        if (source==world::unknown || !scene().residentFeet(source))
            throw campaign::UnsupportedScript("Recruit needs a live model");
        indices.push_back(source);
    }
    return indices;
}

void Session::moveFollowers(const campaign::PartyUpdate &next)
{
    // A scripted selection change alone must not rebind collision capsules.
    if (std::equal(next.active.begin(),next.active.end(),files.party.party.begin(),files.party.party.end(),
                   [](const auto &a,const auto &b) { return a.id==b.id; })) return;
    const auto indices=recruitModels(next);
    auto assigned=partyPlacements, placed=residents;
    std::set<unsigned> retained;
    for (const auto &member : next.active) retained.insert(member.id);
    const auto first=scene().pack().partySize();
    unsigned joined=0,departed=0;
    for (unsigned slot=first;slot<scene().partySize();++slot) {
        const auto id=files.party.party.at(slot).id;
        if (!retained.count(id)) ++departed;
        if (const auto it=instances.find(id);it!=instances.end()) {
            assigned.erase(it->second);
            placed[it->second]=scene().partyResident(slot);
        }
    }
    for (unsigned slot=first;slot<next.active.size();++slot) {
        const auto id=next.active[slot].id;
        if (!partySlot(id)) ++joined;
        if (const auto it=instances.find(id);it!=instances.end()) {
            assigned[it->second]=slot;
            placed.erase(it->second);
        }
    }
    // The collision world checks the complete proposed capsule set before
    // it releases any existing follower. Publish script bindings afterwards.
    if (!current->setRecruits(indices))
        throw campaign::UnsupportedScript("Blocked follower placement");
    residents.swap(placed);
    partyPlacements.swap(assigned);
    totals.joined+=joined;
    totals.departed+=departed;
}

void Session::updateFollowers(const campaign::AreaEffects &effects)
{
    auto &state=states.at(name());
    auto &global=files.saved ? files.saved->inventory.value() : files.createdInventory.value();
    auto *placed=state.equipment ? &*state.equipment : nullptr;
    const auto previous=controlled();
    campaign::applyParty(effects,files.party,global,placed);
    if (controlled()!=previous) {
        leaderDirection={};
        leaderTurn.reset();
    }

    for (const auto &[id,change] : effects.actorUpdates) {
        if (change.eventScript) changedScripts.insert(id);
        // Preserve the event's presentation state across interrupted actions.
        // The GXM backend does not draw the ribbon yet.
        if (change.weaponTrail && animationActor(id)) {
            if (*change.weaponTrail) weaponTrails.insert(id);
            else weaponTrails.erase(id);
        }
        if (change.statue) {
            if (const auto rig=animationActor(id)) current->setStatue(*rig,*change.statue);
        }
        if (change.heartbeat) {
            if (*change.heartbeat>0) heartbeats[id]={*change.heartbeat,0};
            else heartbeats.erase(id);
        }
        if (change.aiLevel) {
            if (*change.aiLevel<0) aiLevels.erase(id);
            else aiLevels[id]=*change.aiLevel;
        }
    }
    if (!effects.partyUpdate) return;
    selection=effects.partyUpdate->selected;
    // Transferring the same actor and its equipment must preserve script
    // IDs, local variables and named-object order. Keep a single owner for
    // locals even when a party member has an original world placement.
    auto retain=[&](const campaign::Object &source,int type,bool active) {
        auto [entry,added]=persistent.try_emplace(source.id);
        auto &target=entry->second;
        if (added) {
            target.id=source.id;
            target.tag=source.tag;
            target.type=type;
            if (auto locals=state.locals.extract(source.id))
                target.locals=std::move(locals.mapped());
            liveObjects.erase(source.id);
        }
        target.active=active;
    };
    for (const auto &member : *files.party.pool) {
        retain(member,ScriptConst::OBJECT_TYPE_CREATURE,member.active);
        if (auto it=instances.find(member.id);it!=instances.end())
            if (auto *b=active.behavior(it->second);b && b->package!=world::unknown)
                packages.emplace(member.id,int(b->package));
    }
    for (const auto &[id,item] : global.items)
        retain(item,ScriptConst::OBJECT_TYPE_ITEM,true);
    if (placed) {
        auto release=[&](unsigned id) {
            auto row=persistent.extract(id);
            if (!row) return;
            state.locals[id]=std::move(row.mapped().locals);
            liveObjects.erase(id);
        };
        for (const auto &[id,item] : placed->items) release(id);
        for (const auto &[id,person] : placed->templateActors) release(id);
    }
}

void Session::advanceHeartbeats()
{
    // CCCreature::Update uses a strict comparison, reports actual elapsed
    // game seconds, then clears the timer. No time passes during dialogue.
    for (auto &[id,clock] : heartbeats) {
        if (!partySlot(id)) {
            const auto placed=instances.find(id);
            if (placed==instances.end() || !active.objects.at(placed->second).active) continue;
        }
        clock.elapsed+=1.f/30;
        if (clock.elapsed<=clock.period) continue;
        if (posted.size()>=4096) throw std::runtime_error("Campaign heartbeat queue full");
        campaign::AreaEvent beat;
        beat.creator=id;
        beat.type=ScriptConst::EVENT_TYPE_HEARTBEAT2;
        beat.floats.push_back(clock.elapsed);
        posted.emplace(ticks+1,campaign::Signal{id,id,std::move(beat)});
        clock.elapsed=0;
        ++totals.heartbeats;
    }
}
} // namespace dao::vita::adventure
