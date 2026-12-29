#include "skinning.h"
#include <algorithm>
#include <cmath>

#if defined(DAO_SKINNING_NEON) && defined(__linux__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#endif

namespace dao::vita::skinning {
#ifdef DAO_SKINNING_NEON
void applyNeon(const Vertex *, const Skin *, Vertex *, unsigned, const Palette *, unsigned);
void applyCompiledNeon(const detail::Point *, Vertex *, unsigned, const Palette *, unsigned,
                       const std::vector<std::uint8_t> &);

static bool available()
{
#ifdef __linux__
    return (getauxval(AT_HWCAP) & HWCAP_NEON) != 0;
#else
    return true; // Vita Cortex-A9
#endif
}
#endif

template<class Point>
static void scalar(const Point &v, const Skin &s, Vertex &out, const Palette *pose, unsigned boneCount)
{
    float p[3]{}, n[3]{};
    for (unsigned w = 0; w < 4; ++w) {
        if (!s.weight[w] || s.bone[w] >= boneCount) continue;
        const float weight = s.weight[w] * (1.f / 255);
        const auto *m = pose[s.bone[w]].m;
        for (unsigned i = 0; i < 3; ++i, m += 4) {
            p[i] += weight * (v.x*m[0] + v.y*m[1] + v.z*m[2] + m[3]);
            n[i] += weight * (v.nx*m[0] + v.ny*m[1] + v.nz*m[2]);
        }
    }
    out.x = p[0];
    out.y = p[1];
    out.z = p[2];
    const float length = std::sqrt(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
    const float scale = 127.f / std::max(.001f, length);
    auto quantize = [scale](float x) { return std::int8_t(std::clamp(x*scale, -127.f, 127.f)); };
    out.nx = quantize(n[0]);
    out.ny = quantize(n[1]);
    out.nz = quantize(n[2]);
}

void apply(const Vertex *bind, const Skin *weights, Vertex *result, unsigned count,
           const Palette *pose, unsigned boneCount, bool neon)
{
    if (!count || !boneCount || boneCount > 256) return;
#ifdef DAO_SKINNING_NEON
    if (neon && available()) {
        applyNeon(bind, weights, result, count, pose, boneCount);
        return;
    }
#else
    (void)neon;
#endif
    for (unsigned i = 0; i < count; ++i) scalar(bind[i], weights[i], result[i], pose, boneCount);
}

void detail::applyCompiled(const Point *bind, Vertex *out, unsigned count, const Palette *pose,
                           unsigned boneCount, bool neon, const std::vector<std::uint8_t> &used)
{
#ifdef DAO_SKINNING_NEON
    if (neon && available()) {
        applyCompiledNeon(bind, out, count, pose, boneCount, used);
        return;
    }
#else
    (void)neon;
    (void)used;
#endif
    for (unsigned i = 0; i < count; ++i) scalar(bind[i], bind[i].skin, out[i], pose, boneCount);
}
} // namespace dao::vita::skinning
