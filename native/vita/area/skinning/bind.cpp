#include "skinning.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace dao::vita::skinning {
void BindPose::assign(const Vertex *bind, const Skin *weights, unsigned count)
{
    if (count > 65536) throw std::invalid_argument("Invalid animation mesh");
    if (!count) {
        *this = {};
        return;
    }

    // Compare bit patterns, including signed zero. Static color, UV and
    // the fourth normal byte do not participate in the skinning equation.
    static_assert(offsetof(Vertex, rgba) == 12 && offsetof(Vertex, nx) == 20);
    auto compare = [&](unsigned a, unsigned b) {
        if (int pos = std::memcmp(bind+a, bind+b, 12)) return pos;
        const auto *v = reinterpret_cast<const std::uint8_t *>(bind+a);
        const auto *w = reinterpret_cast<const std::uint8_t *>(bind+b);
        if (int normal = std::memcmp(v+20, w+20, 3)) return normal;
        return std::memcmp(weights+a, weights+b, sizeof(Skin));
    };
    // Equal entries sort by original index, so the first member of
    // each group is always an earlier or equal vertex in the draw.
    std::vector<std::uint16_t> order(count), remap(count);
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](unsigned a, unsigned b) {
        const int diff = compare(a, b);
        return diff ? diff < 0 : a < b;
    });
    unsigned unique = 0;
    for (unsigned i = 0; i < count;) {
        const auto first = order[i];
        do {
            remap[order[i++]] = first;
        } while (i < count && !compare(first, order[i]));
        ++unique;
    }

    *this = {};
    // Avoid expanding near-unique meshes when the seam map would cost
    // more than the repeated points. Weights live in each point either way.
    const bool merge = unique * sizeof(detail::Point) + count * sizeof(std::uint16_t)
                       < count * sizeof(detail::Point);
    vertices.reserve(merge ? unique : count);
    if (merge) source = std::move(remap);
    std::array<bool,256> touched{};
    for (unsigned i = 0; i < count; ++i) {
        if (merge) {
            const auto original = source[i];
            if (original != i) {
                source[i] = source[original];
                continue;
            }
            source[i] = std::uint16_t(vertices.size());
        }
        const auto &v = bind[i];
        const auto &skin = weights[i];
        vertices.push_back({v.x,v.y,v.z,skin,v.nx,v.ny,v.nz,0});
        for (unsigned j = 0; j < 4; ++j)
            if (skin.weight[j]) touched[skin.bone[j]] = true;
    }
    used.reserve(std::count(touched.begin(),touched.end(),true));
    for (unsigned i = 0; i < touched.size(); ++i)
        if (touched[i]) used.push_back(std::uint8_t(i));
}

void BindPose::update(Vertex *out, const Palette *pose, unsigned boneCount, bool neon) const
{
    if (vertices.empty() || !boneCount || boneCount > 256) return;
    detail::applyCompiled(vertices.data(), out, transforms(), pose, boneCount, neon, used);
    // First occurrences stayed in draw order, so source[i] <= i. Read
    // the transformed prefix backwards, before later writes can overwrite
    // it. No extra output buffer or intermediate allocation is required.
    for (auto i = source.size(); i > 0;) {
        --i;
        const auto j = source[i];
        if (i == j) break; // All preceding vertices are already in place.
        auto &dst = out[i];
        const auto &src = out[j];
        dst.x = src.x;
        dst.y = src.y;
        dst.z = src.z;
        dst.nx = src.nx;
        dst.ny = src.ny;
        dst.nz = src.nz;
    }
}
} // namespace dao::vita::skinning
