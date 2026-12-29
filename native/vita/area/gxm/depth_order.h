#pragma once

#include "visibility.h"

namespace dao::vita::gxm {
// For A, B, C, D with LESS_EQUAL, any depth tie goes to the last
// surviving fragment. C, D with LESS_EQUAL followed by B, A with LESS
// makes exactly the same choice. Reverse *triangles* as well as draws.
// The clear depth has no later writer, so anything that could touch the
// far plane must stay in the forward part. Never cross a blended draw.
template<class Draw, class Submit>
void stableDepth(const std::vector<Draw> &draws, Submit submit)
{
    std::size_t pivot = 0, end = 0;
    bool eligible = true;
    for (; end < draws.size() && !draws[end].blend; ++end) {
        const auto &d = draws[end];
        if (!d.count) continue;
        if (!d.reverse) eligible = false;
        if (eligible && d.cut) pivot = end + 1;
    }
    if (pivot == end) pivot = 0;
    for (auto i = pivot; i < end; ++i) submit(draws[i], false);
    while (pivot) submit(draws[--pivot], true);
    for (auto i = end; i < draws.size(); ++i) submit(draws[i], false);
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

inline void reverseTriangles(std::uint16_t *out, const std::uint16_t *src, unsigned count)
{
    while (count) {
        count -= 3;
        std::copy_n(src+count, 3, out);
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
