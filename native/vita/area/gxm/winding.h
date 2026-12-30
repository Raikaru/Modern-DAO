#pragma once

#include "layout.h"
#include <algorithm>
#include <cmath>

namespace dao::vita::gxm {
// The converter sets twoSided whenever the desktop scene builder cannot
// choose a front winding. Older DAVs carry that decision without a sign.
// Recover the sign from the same first-corner normal used by the builder.
inline gfx::Cull staticWinding(const Mesh &mesh, const Vertex *vertices,
                               const std::uint16_t *indices)
{
    if (mesh.flags & (twoSided | cutout | player | billboard | placeable))
        return gfx::Cull::none;
    auto front = gfx::Cull::none;
    for (unsigned i = 0; i < mesh.indexCount; i += 3) {
        const auto &a = vertices[indices[i]];
        const auto &b = vertices[indices[i+1]];
        const auto &c = vertices[indices[i+2]];
        const float bx = b.x-a.x, by = b.y-a.y, bz = b.z-a.z;
        const float cx = c.x-a.x, cy = c.y-a.y, cz = c.z-a.z;
        const float x = by*cz-bz*cy, y = bz*cx-bx*cz, z = bx*cy-by*cx;
        const float dot = x*a.nx + y*a.ny + z*a.nz;
        // Each component was rounded to 1/127. A nearly tangent normal
        // can change sign during packing and supplies no reliable vote.
        const float bound = .5001f*(std::abs(x)+std::abs(y)+std::abs(z)) + 127.e-8f;
        if (!std::isfinite(dot)) return gfx::Cull::none;
        if (std::abs(dot) <= bound) continue;
        const auto vote = dot > 0 ? gfx::Cull::frontCCW : gfx::Cull::frontCW;
        if (front != gfx::Cull::none && front != vote) return gfx::Cull::none;
        front = vote;
    }
    return front;
}

inline gfx::Cull instanceWinding(gfx::Cull front, const Instance &instance)
{
    if (front == gfx::Cull::none || (instance.tint >> 24) != 255) return gfx::Cull::none;
    const auto *m = instance.model;
    // Keep mirrored, degenerate and very ill-conditioned transforms on
    // the two-sided path. Translation has no effect on orientation.
    const float det = (m[1]*m[6]-m[2]*m[5])*m[8] +
                      (m[2]*m[4]-m[0]*m[6])*m[9] +
                      (m[0]*m[5]-m[1]*m[4])*m[10];
    float scale = 0;
    for (unsigned i : {0u,1u,2u,4u,5u,6u,8u,9u,10u})
        scale = std::max(scale,std::abs(m[i]));
    return det > .00001f*scale*scale*scale ? front : gfx::Cull::none;
}
} // namespace dao::vita::gxm
