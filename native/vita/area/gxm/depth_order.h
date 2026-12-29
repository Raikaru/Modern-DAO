#pragma once

#include "visibility.h"

namespace dao::vita::gxm {
// For A, B, C, D with LESS_EQUAL, any depth tie goes to the last
// surviving fragment. C, D with LESS_EQUAL followed by B, A with LESS
// makes exactly the same choice. Reverse *triangles* as well as draws.
// LESS would reject a fragment exactly at clear depth. Draw only those
// fragments first, in original order, with EQUAL against the clear.
enum class DepthPass { clear, forward, reverse };

template<class Draw, class Submit>
void stableDepth(const std::vector<Draw> &draws, Submit submit)
{
    std::size_t pivot = 0, end = 0;
    unsigned extraDraws = 0, extraIndices = 0;
    bool eligible = true;
    for (; end < draws.size() && !draws[end].blend; ++end) {
        const auto &d = draws[end];
        if (!d.count) continue;
        if (!d.reverse) eligible = false;
        if (eligible && d.atClear) {
            // Bound the cost of drawing a few skyline meshes twice.
            // Leave a larger surface and the rest of the pass forward.
            if (++extraDraws > 8 || d.count > 6144-extraIndices) eligible = false;
            else extraIndices += d.count;
        }
        if (eligible && d.cut) pivot = end + 1;
    }
    if (pivot == end) pivot = 0;
    if (extraDraws) {
        for (std::size_t i = 0; i < pivot; ++i)
            if (draws[i].count && draws[i].atClear) submit(draws[i], DepthPass::clear);
    }
    for (auto i = pivot; i < end; ++i) submit(draws[i], DepthPass::forward);
    while (pivot) submit(draws[--pivot], DepthPass::reverse);
    for (auto i = end; i < draws.size(); ++i) submit(draws[i], DepthPass::forward);
}

inline bool beforeFarPlane(const Bounds &box, const gfx::Matrix &m)
{
    // Bound W-Z after accounting for cancellation in both dot products,
    // perspective division and depth quantization near the clear value.
    const auto *z = m.data()+8, *w = m.data()+12;
    float minimum = w[3] - z[3], scale = std::abs(w[3]) + std::abs(z[3]);
    for (unsigned j = 0; j < 3; ++j) {
        const float q = w[j]-z[j];
        minimum += q*box.center[j] - std::abs(q)*box.extent[j];
        scale += (std::abs(w[j]) + std::abs(z[j])) * (std::abs(box.center[j]) + box.extent[j]);
    }
    return minimum > .00001f * scale;
}

inline void reverseTriangles(std::uint16_t *out, const std::uint16_t *src, unsigned count,
                             const std::uint16_t *local = nullptr)
{
    while (count) {
        count -= 3;
        if (local) {
            for (unsigned k = 0; k < 3; ++k) out[k] = local[src[count+k]];
        } else {
            std::copy_n(src+count, 3, out);
        }
        out += 3;
    }
}

inline IndexSpan reverseSpan(IndexSpan span, unsigned count)
{
    if (!span.count) return {};
    const auto begin = count - span.first - span.count;
    // A mesh can end in an odd triangle. If trimming the suffix leaves
    // an odd start, include one of the rejected triangles for alignment.
    const auto extra = (begin & 1) ? 3u : 0u;
    return {begin - extra, span.count + extra};
}
} // namespace dao::vita::gxm
