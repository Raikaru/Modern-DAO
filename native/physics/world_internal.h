#pragma once

#include "world.h"
#include <box3d/box3d.h>

namespace dao::collision::detail {

inline b3Vec3 toBox(Vec3 v) { return {v.x, v.y, v.z}; }
inline Vec3 toGame(b3Vec3 v) { return {v.x, v.y, v.z}; }

// Low 32 bits are the exterior contact groups. Inset contacts use the same
// groups shifted up by 32 (only groups 1..8 in DAO). Queries are independent.
constexpr uint64_t rayBit = uint64_t{1} << 48;
constexpr uint64_t movementBit = uint64_t{1} << 49;
constexpr uint64_t meshBit = uint64_t{1} << 50;

inline b3QueryFilter query(bool creatureOnly)
{
    auto filter = b3DefaultQueryFilter();
    filter.categoryBits = creatureOnly ? movementBit : rayBit;
    filter.maskBits = UINT32_MAX;
    return filter;
}

Motion move(b3WorldId world, port::physics::Capsule capsule, Vec3 center, float dx, float dy);

} // namespace dao::collision::detail
