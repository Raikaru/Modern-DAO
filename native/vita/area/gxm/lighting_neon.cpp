#include "lighting.h"

#include <arm_neon.h>
#include <cstddef>
#include <cstring>

namespace dao::vita::gxm::lighting {
namespace {
using F = float32x4_t;
using U = uint32x4_t;

static_assert(offsetof(Vertex, rgba) == 12 && offsetof(Vertex, nx) == 20 && sizeof(Vertex) == 24);

// Read z, color, UV and normal, then deinterleave the two packed attributes.
// Each load stays inside its vertex, including at the very end of a mesh.
U attributes(const Vertex &vertex)
{
    return vreinterpretq_u32_u8(vld1q_u8(reinterpret_cast<const std::uint8_t *>(&vertex) + 8));
}

U normalPair(const Vertex *p)
{
    const auto a = vld1_u8(reinterpret_cast<const std::uint8_t *>(p) + 16);
    const auto b = vld1_u8(reinterpret_cast<const std::uint8_t *>(p + 1) + 16);
    return vreinterpretq_u32_u8(vcombine_u8(a, b));
}

F inverseLength(F squared)
{
    const auto zero = vceqq_u32(vreinterpretq_u32_f32(squared), vdupq_n_u32(0));
    const F safe = vbslq_f32(zero, vdupq_n_f32(1), squared);
    F r = vrsqrteq_f32(safe);
    // Refine the eight-bit estimate twice to recover float precision.
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(safe, r), r));
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(safe, r), r));
    return vbslq_f32(zero, vdupq_n_f32(0), r);
}

// ARMv7 scalar operands to vector arithmetic address the low D registers.
// Keep four coefficients in each quad register and select a constant lane.
template<unsigned lane>
F mul(F v, F k)
{
    if constexpr (lane < 2) return vmulq_lane_f32(v, vget_low_f32(k), lane);
    else return vmulq_lane_f32(v, vget_high_f32(k), lane - 2);
}

template<unsigned lane>
F addMul(F v, F w, F k)
{
    if constexpr (lane < 2) return vmlaq_lane_f32(v, w, vget_low_f32(k), lane);
    else return vmlaq_lane_f32(v, w, vget_high_f32(k), lane - 2);
}

struct Coefficients {
    F xy, tilt, sunZ, ambient, direct, material;
};

template<unsigned k, bool white>
U channel(const Coefficients &l, F ambient, F direct, U rgba)
{
    const F light = addMul<k>(mul<k>(ambient, l.ambient), direct, l.direct);
    F value;
    if constexpr (white) {
        value = addMul<k>(vdupq_n_f32(.5f), light, l.material);
    } else {
        if constexpr (k > 0) rgba = vshrq_n_u32(rgba, 8*k);
        const F color = mul<k>(vcvtq_f32_u32(vandq_u32(rgba, vdupq_n_u32(255))), l.material);
        value = vmlaq_f32(vdupq_n_f32(.5f), color, light);
    }
    // Unsigned conversion saturates negative values to zero.
    const U byte = vminq_u32(vcvtq_u32_f32(value), vdupq_n_u32(255));
    if constexpr (k == 0) return byte;
    else return vshlq_n_u32(byte, 8*k);
}

template<bool whiteUpright>
inline U shade(const Coefficients &l, U normals, U rgba, std::uint32_t tint)
{
    // Shift each signed normal byte into the high byte before sign extension.
    const auto packed = vreinterpretq_s32_u32(normals);
    const F a = vcvtq_n_f32_s32(vshlq_n_s32(packed, 24), 24);
    const F b = vcvtq_f32_s32(vshrq_n_s32(vshlq_n_s32(packed, 16), 24));
    const F c = vcvtq_f32_s32(vshrq_n_s32(vshlq_n_s32(packed, 8), 24));

    F x = addMul<1>(mul<0>(a, l.xy), b, l.xy);
    F y = addMul<3>(mul<2>(a, l.xy), b, l.xy);
    F z = mul<3>(c, l.sunZ);
    if constexpr (!whiteUpright) {
        x = addMul<0>(x, c, l.tilt);
        y = addMul<1>(y, c, l.tilt);
        z = vaddq_f32(addMul<3>(mul<2>(a, l.tilt), b, l.tilt), z);
    }
    const F squared = vmlaq_f32(vmlaq_f32(vmulq_f32(x, x), y, y), z, z);
    const F sun = addMul<2>(addMul<1>(mul<0>(x, l.sunZ), y, l.sunZ), z, l.sunZ);
    const F scale = mul<3>(inverseLength(squared), l.ambient);
    const F direct = vmaxq_f32(vdupq_n_f32(0), mul<3>(vmulq_f32(sun, scale), l.direct));
    const F ambient = vmlaq_n_f32(vdupq_n_f32(.9f), vmulq_f32(z, scale), .25f);

    U result;
    if constexpr (whiteUpright) {
        result = vdupq_n_u32(tint & 0xff000000u);
    } else {
        // For byte products p, (p + 127) / 255 == (q + (q >> 8)) >> 8
        // with q = p + 128. Keep the alpha computation entirely integral.
        const U q = vmlaq_n_u32(vdupq_n_u32(128), vshrq_n_u32(rgba, 24), tint >> 24);
        result = vshlq_n_u32(vshrq_n_u32(vsraq_n_u32(q, q, 8), 8), 24);
    }
    const U red = channel<0, whiteUpright>(l, ambient, direct, rgba);
    const U green = channel<1, whiteUpright>(l, ambient, direct, rgba);
    const U blue = channel<2, whiteUpright>(l, ambient, direct, rgba);
    return vorrq_u32(vorrq_u32(red, green), vorrq_u32(blue, result));
}
} // namespace

void packNeon(TexturedVertex *dst, const Vertex *src, unsigned count)
{
    // Keep the three position words bit-for-bit, replacing the source
    // color with UV. Write a full sequential vector into uncached memory.
    static_assert(offsetof(Vertex, u) == 16);
    for (unsigned i = 0; i < count; ++i) {
        const auto *bytes = reinterpret_cast<const std::uint8_t *>(src+i);
        auto words = vreinterpretq_u32_u8(vld1q_u8(bytes));
        std::uint32_t uv;
        std::memcpy(&uv, bytes + offsetof(Vertex,u), sizeof(uv));
        words = vsetq_lane_u32(uv, words, 3);
        vst1q_u8(reinterpret_cast<std::uint8_t *>(dst+i), vreinterpretq_u8_u32(words));
    }
}

unsigned illuminateNeon(const Light &l, const Header &header, const Vertex *v, unsigned count,
                        std::uint32_t tint, std::uint32_t *out)
{
    const unsigned end = count & ~3u;
    const Coefficients k{
        {l.x.x, l.y.x, l.x.y, l.y.y},
        {l.z.x, l.z.y, l.x.z, l.y.z},
        {l.sun.x, l.sun.y, l.sun.z, l.z.z},
        {header.ambient[0], header.ambient[1], header.ambient[2], l.orientation},
        {header.direct[0], header.direct[1], header.direct[2], l.sunScale},
        {l.material[0], l.material[1], l.material[2], 0}
    };
    unsigned i = 0;
    // Walking characters commonly have a yaw-only transform and white vertex
    // colors. Check the actual values and stop specializing at the first tint.
    if (l.x.z == 0 && l.y.z == 0 && l.z.x == 0 && l.z.y == 0) {
        auto white = k;
        white.material = vmulq_n_f32(white.material, 255);
        for (; i < end; i += 4) {
            const Vertex *p = v + i;
            if ((p[0].rgba & p[1].rgba & p[2].rgba & p[3].rgba) != 0xffffffffu) break;
            const auto n = vuzpq_u32(normalPair(p), normalPair(p + 2)).val[1];
            vst1q_u32(out + i, shade<true>(white, n, vdupq_n_u32(0), tint));
        }
    }
    for (; i < end; i += 4) {
        const Vertex *p = v + i;
        const auto first = vuzpq_u32(attributes(p[0]), attributes(p[1]));
        const auto last = vuzpq_u32(attributes(p[2]), attributes(p[3]));
        const auto pair = vuzpq_u32(first.val[1], last.val[1]);
        vst1q_u32(out + i, shade<false>(k, pair.val[1], pair.val[0], tint));
    }
    return end;
}
} // namespace dao::vita::gxm::lighting
