#include "skinning.h"
#include <algorithm>
#include <cmath>
#include <new>

#if defined(DAO_SKINNING_NEON) && defined(__linux__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#endif

namespace dao::vita::skinning {
#ifdef DAO_SKINNING_NEON
void applyNeon(const Vertex *, const Skin *, Vertex *, unsigned, const Palette *, unsigned);
void applyCompiledNeon(const detail::Point *, Vertex *, unsigned, const Palette *, unsigned,
                       const std::vector<std::uint8_t> &);
#ifdef DAO_AREA_WALK_CACHE_MIB
void sampleWalkNeon(Vertex *, const detail::WalkBlock *, const detail::WalkBlock *,
                    const detail::WalkBlock *, unsigned, WalkPhase);
#endif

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
static void weighted(const Point &v, const Skin &s, const Palette *pose, unsigned boneCount,
                     float (&p)[3], float (&n)[3])
{
    for (unsigned w = 0; w < 4; ++w) {
        if (!s.weight[w] || s.bone[w] >= boneCount) continue;
        const float weight = s.weight[w] * (1.f / 255);
        const auto *m = pose[s.bone[w]].m;
        for (unsigned i = 0; i < 3; ++i, m += 4) {
            p[i] += weight * (v.x*m[0] + v.y*m[1] + v.z*m[2] + m[3]);
            n[i] += weight * (v.nx*m[0] + v.ny*m[1] + v.nz*m[2]);
        }
    }
}

static void store(Vertex &out, const float (&p)[3], const float (&n)[3])
{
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

template<class Point>
static void scalar(const Point &v, const Skin &s, Vertex &out, const Palette *pose, unsigned boneCount)
{
    float p[3]{}, n[3]{};
    weighted(v,s,pose,boneCount,p,n);
    store(out,p,n);
}

#ifdef DAO_AREA_WALK_CACHE_MIB
std::size_t WalkCache::build(const Vertex *bind, const Skin *skins, unsigned count, const Palette *palettes,
                             unsigned length, unsigned stride, unsigned bones, std::size_t budget)
{
    *this = {};
    if (!count || count>65536 || length<2 || length>600 || !bones || bones>256 || stride<bones) return 0;
    const unsigned groups = (count+3)/4;
    if (groups>budget/sizeof(detail::WalkBlock)/length) return 0;
    poses.reset(new(std::nothrow) detail::WalkBlock[groups*length]);
    if (!poses) return 0;
    vertices = count;
    blocks = groups;
    frames = length;
    // Skinning is linear in each palette term. Evaluate each key only
    // once and keep full precision through both interpolation stages.
    for (unsigned f=0; f<frames; ++f) {
        const auto *palette = palettes+std::size_t(f)*stride;
        for (unsigned i=0; i<count; ++i) {
            float p[3]{}, n[3]{};
            weighted(bind[i],skins[i],palette,bones,p,n);
            auto &block = poses[f*blocks+i/4];
            const auto j = i%4;
            block.x[j] = p[0]; block.y[j] = p[1]; block.z[j] = p[2];
            block.nx[j] = n[0]; block.ny[j] = n[1]; block.nz[j] = n[2];
        }
    }
    return bytes();
}

bool WalkCache::sample(Vertex *output, WalkPhase phase, bool neon) const
{
    if (!poses || phase.a>=frames || phase.b>=frames) return false;
    const auto *rest = poses.get(), *a = rest+phase.a*blocks, *b = rest+phase.b*blocks;
    unsigned first = 0;
#ifdef DAO_SKINNING_NEON
    if (neon && available()) {
        sampleWalkNeon(output,rest,a,b,vertices/4,phase);
        first = vertices & ~3u;
    }
#else
    (void)neon;
#endif
    for (unsigned i=first; i<vertices; ++i) {
        const unsigned g = i/4, j = i%4;
        const auto mix = [&](auto member) {
            const float u = (a[g].*member)[j], v = (b[g].*member)[j];
            const float moving = u + phase.t*(v-u);
            if (phase.blend==1) return moving;
            const float base = (rest[g].*member)[j];
            return base + phase.blend*(moving-base);
        };
        using Block = detail::WalkBlock;
        const float p[]{mix(&Block::x),mix(&Block::y),mix(&Block::z)};
        const float n[]{mix(&Block::nx),mix(&Block::ny),mix(&Block::nz)};
        store(output[i],p,n);
    }
    return true;
}
#endif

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
