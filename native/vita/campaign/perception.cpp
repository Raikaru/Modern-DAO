#include "perception.h"
#include "properties.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>

namespace dao::vita::campaign {
namespace {
using namespace ScriptConst;

bool enabled(const ItemHolder &holder, int type)
{
    return std::find(holder.disabledEvents.begin(),holder.disabledEvents.end(),type)
        == holder.disabledEvents.end();
}

GroupMember membership(const AreaContext &context, unsigned id)
{
    if (context.progression) {
        const auto &current = context.progression->memberships;
        if (auto it = current.find(id); it != current.end()) return it->second;
    }
    if (!context.groupMember) throw UnsupportedScript("Missing perception group");
    return context.groupMember(id);
}

struct Creature {
    unsigned id;
    const ItemHolder *holder;
    GroupMember group;
    ScriptVector position;
    float range{};
    int stealth{};
    bool party{}, active{};
};

Creature observe(const AreaContext &context, const PerceptionRules &rules, unsigned id)
{
    const auto *holder = context.holder(id);
    if (!holder || !holder->combatantType) throw UnsupportedScript("Missing perception combatant type");
    const auto *actor = context.actorData(id);
    if (!actor || !actor->stealth) throw UnsupportedScript("Missing perception stealth state");
    Creature result{id,holder,membership(context,id),{}};
    result.stealth = *actor->stealth;
    result.party = std::any_of(context.party.begin(),context.party.end(),
                              [id](const auto &member) { return member.id == id; });
    const auto *object = context.lookupObject(id);
    if (!result.party && (!object || !object->active)) return result;
    auto location = context.location(id);
    if (!location || location->area != context.area.id) return result;
    result.position = location->position;
    const float hp = context.statistics
        ? context.statistics->get(context,{},id,PROPERTY_DEPLETABLE_HEALTH,PROPERTY_VALUE_CURRENT)
        : context.property(id,PROPERTY_DEPLETABLE_HEALTH,PROPERTY_VALUE_CURRENT);
    if (!(hp >= 1.f)) return result;
    result.active = true;
    if (*holder->combatantType == CREATURE_TYPE_COMBATANT) {
        const auto found = rules.classes.find(actor->resource);
        if (found == rules.classes.end()) throw UnsupportedScript("Unknown perception template");
        result.range = rules.ranges[found->second];
    }
    return result;
}

bool maySend(const Creature &observer, const Creature *other, int type)
{
    return enabled(*observer.holder,type) &&
        (!other || other->party || (*observer.holder->combatantType != CREATURE_TYPE_NON_COMBATANT &&
                                    *other->holder->combatantType != CREATURE_TYPE_NON_COMBATANT));
}

void appear(std::vector<Signal> &queue, const Creature &observer, const Creature &target,
            bool hostile, bool changed)
{
    if (!maySend(observer,&target,EVENT_TYPE_PERCEPTION_APPEAR)) return;
    AreaEvent event;
    event.type = EVENT_TYPE_PERCEPTION_APPEAR;
    event.target = target.id;
    event.integers = {int(hostile),target.stealth,int(changed),0};
    event.objects = {target.id};
    queue.push_back({observer.id,observer.id,std::move(event)});
}

void disappear(std::vector<Signal> &queue, const Creature &observer, const Creature *target,
               unsigned id, bool hostile)
{
    if (!maySend(observer,target,EVENT_TYPE_PERCEPTION_DISAPPEAR)) return;
    AreaEvent event;
    event.type = EVENT_TYPE_PERCEPTION_DISAPPEAR;
    event.target = id;
    event.objects = {id};
    event.flags = {int(hostile)};
    queue.push_back({observer.id,observer.id,std::move(event)});
}

float planarSquared(ScriptVector a, ScriptVector b)
{
    const auto x = a.x - b.x, y = a.y - b.y;
    return x*x + y*y;
}
} // namespace

std::optional<Signal> creatureSpawn(const AreaContext &context, unsigned actor)
{
    const auto *holder = context.holder(actor);
    if (!holder) throw UnsupportedScript("Missing spawn metadata");
    if (!enabled(*holder,EVENT_TYPE_SPAWN)) return {};
    AreaEvent event;
    event.type = EVENT_TYPE_SPAWN;
    event.target = actor;
    return Signal{actor,actor,std::move(event)};
}

std::optional<Signal> checkRoamDistance(unsigned actor, ItemHolder &holder, ScriptVector position,
                                        unsigned elapsedMs)
{
    auto &roam = holder.roam;
    if (holder.statue || holder.combatantType != CREATURE_TYPE_COMBATANT || !roam.radius) return {};
    std::optional<Signal> signal;
    if (roam.timerMs > 2000) {
        const float z = position.z - roam.center.z;
        const bool beyond = std::sqrt(planarSquared(position,roam.center) + z*z) > roam.radius;
        if (beyond && !roam.returning) {
            AreaEvent event;
            event.type = EVENT_TYPE_ROAM_DIST_EXCEEDED;
            event.target = actor;
            signal = Signal{actor,actor,std::move(event)};
        }
        roam.returning = beyond;
        roam.timerMs = 0;
    }
    roam.timerMs += elapsedMs;
    return signal;
}

void notifyPerception(PerceptionState &state, const AreaContext &context, const AreaEffects &effects)
{
    if (effects.memberships.empty() && effects.groupChanges.empty()) return;
    if (!context.hostility) throw UnsupportedScript("Missing perception hostility");
    for (const auto &[observer,targets] : state.perceived) {
        const auto a = membership(context,observer).group;
        for (auto target : targets) {
            const auto b = membership(context,target).group;
            for (const auto &edit : effects.memberships) {
                if (edit.object != observer && edit.object != target) continue;
                const auto group = edit.object == observer ? b : a;
                if (context.hostility->get(group,edit.previous.group) !=
                    context.hostility->get(group,edit.next.group))
                    state.pendingHostility[observer].push_back(target);
            }
            for (const auto &edit : effects.groupChanges)
                if ((a == edit.first && b == edit.second) || (b == edit.first && a == edit.second))
                    state.pendingHostility[observer].push_back(target);
        }
    }
}

PerceptionUpdate updatePerception(const Interactions &interactions, const AreaContext &context,
                                  const std::vector<unsigned> &ids, const SightTest &sight,
                                  unsigned elapsedMs)
{
    if (!interactions.perception || !context.perception || !context.hostility ||
        !context.location || !context.lookupObject || !context.roomsVisible ||
        (!context.statistics && !context.property))
        throw UnsupportedScript("Missing area perception inputs");
    const auto &rules = *interactions.perception;
    const auto &state = *context.perception;
    PerceptionUpdate update;
    // Evaluate actor metadata, location and current health once per tick.
    // Work from a stable view while building the ordered list of events.
    std::vector<Creature> actors;
    actors.reserve(ids.size());
    std::map<unsigned,std::size_t> index;
    for (auto id : ids)
        if (index.emplace(id,actors.size()).second) actors.push_back(observe(context,rules,id));
    auto lookup = [&](unsigned id) -> const Creature * {
        auto row = index.find(id);
        return row == index.end() ? nullptr : &actors[row->second];
    };
    for (const auto &a : actors) {
        if (!a.active || *a.holder->combatantType != CREATURE_TYPE_COMBATANT) continue;
        auto hostile = [&](const Creature &b) { return context.hostility->hostile(a.group,b.group); };
        if (auto it = state.pendingHostility.find(a.id); it != state.pendingHostility.end()) {
            for (auto id : it->second)
                if (const auto *b = lookup(id)) appear(update.queued,a,*b,hostile(*b),true);
            update.notified.push_back(a.id);
        }
        const auto timer = state.stealthCountdown.find(a.id);
        const float initial = timer == state.stealthCountdown.end() ? 0.f : timer->second;
        float remaining = initial - float(elapsedMs);
        const bool due = remaining <= 0;
        bool encounteredStealth = false;
        auto resetCountdown = [&](const Creature &b, bool force) {
            encounteredStealth = true;
            if (a.party != b.party && (force || remaining <= 0)) remaining = rules.stealthIntervalMs;
        };
        // IsStillPerceived uses a strict planar limit and never casts a
        // second sight ray. Loss precedes the search for new contacts.
        const auto known = state.perceived.find(a.id);
        const auto start = update.pairs.size();
        if (known != state.perceived.end()) for (auto id : known->second) {
            const auto *b = lookup(id);
            const bool enemy = b && hostile(*b);
            if (b && b->active && planarSquared(a.position,b->position) < 60.f*60.f &&
                context.roomsVisible(a.id,id)) {
                if (!enemy || !b->stealth) continue;
                resetCountdown(*b,true);
            }
            disappear(update.queued,a,b,id,enemy);
            update.pairs.push_back({a.id,id,false,a.id == context.controlled});
        }
        const auto losses = update.pairs.size();
        const float radius2 = a.range * a.range;
        for (const auto &b : actors) {
            if (a.id == b.id || !b.active) continue;
            const auto z = a.position.z - b.position.z;
            if (!(planarSquared(a.position,b.position) + z*z <= radius2)) continue;
            if (known != state.perceived.end() && known->second.count(b.id)) {
                // A contact just lost may return in the same update, for
                // example when the configured range exceeds 60 metres.
                auto lost = start;
                while (lost < losses && update.pairs[lost].target != b.id) ++lost;
                if (lost == losses) continue;
            }
            if (!context.roomsVisible(a.id,b.id)) continue;
            const bool enemy = hostile(b);
            if (enemy) {
                if (!sight) throw UnsupportedScript("Missing hostile line of sight");
                auto from = a.position, to = b.position;
                from.z += 1.8f;
                to.z += 1.8f;
                if (!sight(a.id,b.id,from,to)) continue;
                if (b.stealth) {
                    resetCountdown(b,false);
                    if (due) appear(update.queued,a,b,true,false);
                    continue;
                }
            }
            update.pairs.push_back({a.id,b.id,true,a.party});
            appear(update.queued,a,b,enemy,false);
        }
        if (!encounteredStealth || remaining < 0) remaining = 0;
        if (remaining != initial) update.timers.emplace_back(a.id,remaining);
    }
    return update;
}

void PerceptionUpdate::apply(PerceptionState &state) const
{
    for (const auto &edit : pairs) {
        if (edit.add) {
            state.perceived[edit.observer].insert(edit.target);
            if (edit.updateSeen) state.seenByParty.insert(edit.target);
        } else {
            auto row = state.perceived.find(edit.observer);
            if (row != state.perceived.end()) {
                row->second.erase(edit.target);
                if (row->second.empty()) state.perceived.erase(row);
            }
            if (edit.updateSeen) state.seenByParty.erase(edit.target);
        }
    }
    for (const auto &[id,ms] : timers) {
        if (ms > 0) state.stealthCountdown[id] = ms;
        else state.stealthCountdown.erase(id);
    }
    for (auto id : notified) state.pendingHostility.erase(id);
}
} // namespace dao::vita::campaign
