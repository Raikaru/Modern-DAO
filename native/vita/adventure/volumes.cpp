#include "session.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <stdexcept>

namespace dao::vita::adventure {

void Session::validateVolumes(const campaign::AreaEffects &changes)
{
    const auto &volumes = states.at(name()).volumes;
    std::set<unsigned> additions;
    for (const auto &op : changes.applications) {
        if (op.effect.type!=5 || op.effect.invalid) continue;
        const auto created=campaign::AbilityVolume::create(op,context(op.target));
        const auto id=created.object.id;
        if (!std::binary_search(changes.issuedIds.begin(),changes.issuedIds.end(),id) ||
            volumes.count(id) || !additions.insert(id).second)
            throw campaign::UnsupportedScript("Invalid area-effect ID");
    }
}

void Session::applyVolumes(const campaign::AreaEffects &changes)
{
    auto &volumes=states.at(name()).volumes;
    for (const auto &op : changes.applications) {
        if (op.effect.type!=5 || op.effect.invalid) continue;
        auto created=campaign::AbilityVolume::create(op,context(op.target));
        const auto id=created.object.id;
        tags.add(created.object.tag,id);
        volumes.emplace(id,std::move(created));
    }
    // Stop a removed spell's delayed pulses before delivering other signals
    // already due at this tick. The creator's other spells remain active.
    if (!changes.removals.empty()) updateVolumes(false);
}

void Session::updateVolumes(bool scan)
{
    auto &state=states.at(name());
    if (state.volumes.empty() || !files.effects) return;
    std::vector<std::pair<unsigned,campaign::ScriptVector>> actors;
    if (scan) for (const auto id : effectOwners(state.id)) {
        if (id==state.id) continue;
        const auto *record=lookup(id);
        if (!record || record->type!=ScriptConst::OBJECT_TYPE_CREATURE || !record->active) continue;
        if (const auto at=location(id)) actors.emplace_back(id,at->position);
    }
    for (auto it=state.volumes.begin(); it!=state.volumes.end();) {
        auto &[id,volume]=*it;
        if (!volume.live(*files.effects)) {
            for (auto event=posted.begin();event!=posted.end();) {
                if (event->second.recipient==id) event=posted.erase(event);
                else ++event;
            }
            tags.remove(volume.object.tag,id);
            state.locals.erase(id);
            it=state.volumes.erase(it);
            continue;
        }
        if (!scan) { ++it; continue; }
        const auto at=volume.holder==state.id ? std::optional{volume.at} : location(volume.holder);
        if (at) {
            for (auto &ev : volume.update(*at,actors)) {
                if (posted.size()>=4096) throw campaign::UnsupportedScript("Area-effect event limit");
                posted.emplace(ticks,campaign::Signal{id,id,std::move(ev),0});
            }
        }
        ++it;
    }
}

void Session::volumeEvent(unsigned id,const campaign::AreaEvent &event)
{
    auto &state=states.at(name());
    const auto &volume=state.volumes.at(id);
    if (volume.handler.empty()) return;
    auto ctx=context(id);
    ctx.owner=volume.object;
    if (const auto it=state.locals.find(id);it!=state.locals.end()) ctx.owner.locals=it->second;
    ctx.handler=volume.handler;
    auto changes=files.rules.scripts.dispatch(ctx,event);
    dispatch(world::unknown,std::move(changes));
    ++totals.objectEvents;
}
} // namespace dao::vita::adventure
