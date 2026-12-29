#include "debug.h"
#include "world_internal.h"

namespace dao::collision {
namespace {
struct Output {
    DrawLine line;
    void *context;
};

void bounds(b3AABB aabb, b3HexColor color, void *user)
{
    auto &sink = *static_cast<Output *>(user);
    auto lo = aabb.lowerBound, hi = aabb.upperBound;
    auto corner = [&](int index) {
        return Vec3{index & 1 ? hi.x : lo.x, index & 2 ? hi.y : lo.y, index & 4 ? hi.z : lo.z};
    };
    for (int i = 0; i < 8; ++i)
        for (int axis : {1, 2, 4})
            if (!(i & axis)) sink.line(sink.context, corner(i), corner(i | axis), unsigned(color));
}
} // namespace

void drawBounds(const World &world, Vec3 origin, float radius, DrawLine line, void *context)
{
    Output output{line, context};
    auto d = b3DefaultDebugDraw();
    d.context = &output;
    d.drawShapes = false;
    d.drawBounds = true;
    d.DrawBoundsFcn = bounds;
    d.DrawSegmentFcn = [](b3Pos a, b3Pos b, b3HexColor color, void *user) {
        auto &sink = *static_cast<Output *>(user);
        sink.line(sink.context, detail::toGame(a), detail::toGame(b), unsigned(color));
    };
    if (radius > 0) {
        d.drawingBounds.lowerBound = {origin.x - radius, origin.y - radius, origin.z - radius};
        d.drawingBounds.upperBound = {origin.x + radius, origin.y + radius, origin.z + radius};
    }
    b3World_Draw(detail::QueryAccess::world(world), &d, UINT64_MAX);
}
} // namespace dao::collision
