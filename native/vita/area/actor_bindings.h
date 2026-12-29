#pragma once

#include "format.h"
#include "../world/area.h"

namespace dao::vita {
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

// For --area-actors scenes only. Match before snapping feet to collision.
// Saved residents may have moved since placement and do not carry IDs.
inline unsigned residentFor(const world::Area &area, unsigned objectIndex, const Population &population)
{
    if (objectIndex>=area.objects.size() || population.count>Population::capacity) return world::unknown;
    const auto &o = area.objects[objectIndex];
    if (o.type!=world::Type::creature || !o.active) return world::unknown;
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
    if (result!=world::unknown) {
        for (const auto &other : area.objects)
            if (&other!=&o && other.type==world::Type::creature && other.active &&
                other.feet.x==o.feet.x && other.feet.y==o.feet.y && other.feet.z==o.feet.z &&
                other.yaw==o.yaw) return world::unknown;
    }
    return result;
}
} // namespace dao::vita
