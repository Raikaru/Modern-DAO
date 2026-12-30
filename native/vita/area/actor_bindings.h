#pragma once

#include "format.h"
#include "template_actor.h"
#include "../world/area.h"
#include <optional>

namespace dao::vita {
// A living creature can start on the floor until a script wakes it.
// CREATURE_SPAWN_DEAD=1 is a corpse and 2 is the held prone pose.
inline bool simulatesDeath(const world::Area &area, const world::Object &actor)
{
    const auto *state = area.variable(actor,"CREATURE_SPAWN_DEAD");
    return state && state->type==world::Value::integer && state->data==2;
}

inline bool startsProne(const world::Area &area, const world::Object &actor)
{
    const auto value = [&](const char *name) {
        const auto *v = area.variable(actor,name);
        return v && v->type==world::Value::integer ? v->data : 0u;
    };
    const auto state = value("CREATURE_SPAWN_DEAD");
    return state==1 || state==2 || value("SPAWN_HOSTILE_LYING_ON_GROUND")==1;
}

// The campaign can take a local actor into the traveling party. Use
// exactly one active tag match, never the first of several copies.
inline unsigned activeActorFor(const world::Area &area, std::string_view tag)
{
    unsigned result = world::unknown;
    if (tag.empty()) return result;
    for (unsigned i = 0; i < area.objects.size(); ++i) {
        const auto &o = area.objects[i];
        if (o.type!=world::Type::creature || !o.active || !world::equal(tag,area.text(o.tag))) continue;
        if (result!=world::unknown) return world::unknown;
        result = i;
    }
    return result;
}

inline bool uniqueActorPlacement(const world::Area &area, const world::Object &o, bool activeOnly)
{
    for (const auto &other : area.objects)
        if (&other!=&o && other.type==world::Type::creature && (!activeOnly || other.active) &&
            other.feet.x==o.feet.x && other.feet.y==o.feet.y && other.feet.z==o.feet.z &&
            other.yaw==o.yaw) return false;
    return true;
}

// A traveller is identified by its unique tag. A local encounter can
// instead name the original area and record, including a prone template.
inline std::optional<EncounterSelection> placedEncounter(const world::Area &area, unsigned objectIndex,
                                                          const std::string &directory,
                                                          std::string_view sourceArea = {})
{
    if (directory.empty() || objectIndex>=area.objects.size()) return {};
    const auto &actor = area.objects[objectIndex];
    if (actor.type!=world::Type::creature || actor.record==world::unknown ||
        !actor.resource || (sourceArea.empty() && startsProne(area,actor))) return {};
    const auto *behavior = area.behavior(objectIndex);
    if (behavior && behavior->stealth!=world::unknown && behavior->stealth) return {};
    const auto tag = area.text(actor.tag);
    const auto key = sourceArea.empty() ? templateActorResource(tag) :
                                         placedActorResource(sourceArea,actor.record);
    if (key.empty() || (sourceArea.empty() && area.unique(world::Type::creature,tag)!=&actor) ||
        !uniqueActorPlacement(area,actor,false)) return {};
    return EncounterSelection{{directory,key,actor.record},
                              {actor.feet.x,actor.feet.y,actor.feet.z},actor.yaw,
                              std::string(area.text(actor.resource)),startsProne(area,actor),bool(actor.active)};
}

// For --area-actors scenes only. Match before snapping feet to collision.
// Saved residents may have moved since placement and do not carry IDs.
// A script may change the active bit, so persistent bindings must remain
// unambiguous even when walking back into a previously visited area.
template<unsigned N>
inline unsigned placedResidentFor(const world::Area &area, unsigned objectIndex,
                                  const ResidentRoster<N> &population, bool activeOnly = false)
{
    if (objectIndex>=area.objects.size() || population.count>N) return world::unknown;
    const auto &o = area.objects[objectIndex];
    if (o.type!=world::Type::creature || (activeOnly && !o.active)) return world::unknown;
    const auto placed = [&](const float *feet, float yaw) {
        return feet[0]==o.feet.x && feet[1]==o.feet.y && feet[2]==o.feet.z && yaw==o.yaw;
    };
    unsigned result = world::unknown;
    for (unsigned i = 0; i < population.count; ++i) {
        const auto &actor = population.residents[i].actor;
        if (!placed(actor.spawn,actor.yaw)) continue;
        if (result!=world::unknown) return world::unknown;
        result = i;
    }
    if (result!=world::unknown && !uniqueActorPlacement(area,o,activeOnly)) return world::unknown;
    return result;
}

template<unsigned N>
inline unsigned residentFor(const world::Area &area, unsigned objectIndex, const ResidentRoster<N> &population)
{
    return placedResidentFor(area,objectIndex,population,true);
}
} // namespace dao::vita
