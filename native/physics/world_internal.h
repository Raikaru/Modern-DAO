#pragma once

#include "world.h"
#include <box3d/box3d.h>

namespace dao::collision::detail {

inline b3Vec3 toBox(Vec3 v) { return {v.x, v.y, v.z}; }
inline Vec3 toGame(b3Vec3 v) { return {v.x, v.y, v.z}; }

// Exterior categories use the low 32 bits. Internal contact surfaces have
// separate categories so a scene query never returns a second, inset hit.
constexpr uint64_t rayBit = uint64_t{1} << 48;
constexpr uint64_t movementBit = uint64_t{1} << 49;
constexpr uint64_t sceneBit = uint64_t{1} << 51;

struct QueryAccess {
    static b3WorldId world(const World &world);
    static const ShapeInfo &metadata(b3ShapeId id);
    static const Shape &shape(b3ShapeId id);
    static b3CastOutput raycast(b3ShapeId id, b3Vec3 origin, b3Vec3 displacement);
};

inline b3QueryFilter query(bool creatureOnly)
{
    auto filter = b3DefaultQueryFilter();
    filter.categoryBits = creatureOnly ? movementBit : rayBit;
    filter.maskBits = UINT32_MAX;
    return filter;
}

} // namespace dao::collision::detail
