#pragma once

#include "layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace dao::vita::gxm {
// On the tile renderer, populate opaque depth before running any fragment
// shader that may discard a pixel. Two scans preserve material order within
// either pass without a scratch allocation. Never cross a blended draw.
template<class Draw, class Submit>
void opaqueFirst(const std::vector<Draw> &draws, Submit submit)
{
    for (std::size_t i = 0; i < draws.size();) {
        const auto first = i;
        while (i < draws.size() && !draws[i].blend) {
            if (!draws[i].cut) submit(draws[i]);
            ++i;
        }
        for (auto j = first; j < i; ++j)
            if (draws[j].cut) submit(draws[j]);
        if (i < draws.size()) submit(draws[i++]);
    }
}

// A scene batch can cover several distant pieces of the same material.
// Bound consecutive *index* runs so clipping can shorten either end of a
// draw without copying geometry, changing triangle order or splitting it.
inline constexpr unsigned indicesPerRange = 256 * 3;
static_assert(indicesPerRange % 6 == 0, "Keep all 16-bit index starts word aligned");

inline bool useBounds(const Mesh &mesh)
{
    // Never reject a character using the bind pose. Tiny static meshes
    // cost less to submit directly than to test a second time.
    return !(mesh.flags & player) && mesh.indexCount >= 3*64;
}

struct Bounds {
    float center[3], extent[3];
};

inline Bounds rangeBounds(const Vertex *vertices, const std::uint16_t *indices, unsigned count)
{
    const auto &v = vertices[*indices];
    float lo[3] = {v.x, v.y, v.z}, hi[3] = {v.x, v.y, v.z};
    for (unsigned i = 1; i < count; ++i) {
        const auto &p = vertices[indices[i]];
        lo[0] = std::min(lo[0], p.x); hi[0] = std::max(hi[0], p.x);
        lo[1] = std::min(lo[1], p.y); hi[1] = std::max(hi[1], p.y);
        lo[2] = std::min(lo[2], p.z); hi[2] = std::max(hi[2], p.z);
    }
    Bounds box;
    for (unsigned j = 0; j < 3; ++j) {
        box.center[j] = .5f * (lo[j] + hi[j]);
        box.extent[j] = std::max(box.center[j] - lo[j], hi[j] - box.center[j]);
    }
    return box;
}

inline void appendBounds(std::vector<Bounds> &out, const Vertex *vertices,
                         const std::uint16_t *indices, unsigned count)
{
    while (count) {
        const unsigned length = std::min(count, indicesPerRange);
        out.push_back(rangeBounds(vertices, indices, length));
        count -= length;
        indices += length;
    }
}

// Take the support point of the local box in each homogeneous side
// plane. A box entirely beyond any one plane contains no visible triangle.
// Leave near/far clipping to GXM. The matrix uses the shader's row order.
class SidePlanes {
public:
    explicit SidePlanes(const gfx::Matrix &m)
    {
        for (unsigned j = 0; j < 4; ++j) {
            p[0][j] = m[12+j] + m[j];
            p[1][j] = m[12+j] - m[j];
            p[2][j] = m[12+j] + m[4+j];
            p[3][j] = m[12+j] - m[4+j];
            error[j] = .00001f * (std::abs(m[12+j]) + std::abs(m[j]) + std::abs(m[4+j]));
        }
    }

    bool outside(const Bounds &box) const
    {
        // Bound round-off before combining W with X or Y. Large matrix
        // terms can cancel even when the final plane vector is small.
        const auto *c = box.center, *e = box.extent;
        const float pad = .01f + error[3] + error[0]*(std::abs(c[0])+e[0]) +
                          error[1]*(std::abs(c[1])+e[1]) + error[2]*(std::abs(c[2])+e[2]);
        for (const auto &q : p) {
            const float center = q[0]*c[0] + q[1]*c[1] + q[2]*c[2] + q[3];
            const float radius = std::abs(q[0])*e[0] + std::abs(q[1])*e[1] + std::abs(q[2])*e[2];
            if (center + radius < -pad) return true;
        }
        return false;
    }

private:
    std::array<std::array<float,4>,4> p;
    float error[4];
};

struct IndexSpan { unsigned first, count; };

inline IndexSpan visibleSpan(const Bounds *bounds, unsigned count, const gfx::Matrix &clip)
{
    if (!bounds || !count) return {0, count};
    const SidePlanes planes(clip);
    unsigned first = 0, last = (count - 1) / indicesPerRange;
    while (first <= last && planes.outside(bounds[first])) ++first;
    if (first > last) return {};
    while (first < last && planes.outside(bounds[last])) --last;
    const auto begin = first * indicesPerRange, end = std::min(count, (last+1)*indicesPerRange);
    return {begin, end - begin};
}
} // namespace dao::vita::gxm
