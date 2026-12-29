#include "skinning.h"
#include <arm_neon.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <type_traits>

#if !defined(__arm__) || !defined(__ARM_NEON) || __ARM_ARCH != 7
#error "The Vita skinning kernel requires ARMv7 NEON"
#endif

namespace dao::vita::skinning {
namespace {
// Each three-row matrix is transposed once per mesh. The three useful
// lanes compute x, y and z together. Lane 3 repeats z and is never stored.
struct Columns {
    float32x4_t x, y, z, translation;
};

Columns transpose(const Palette &bone)
{
    // Deinterleave the first two rows and duplicate the last. Both loads
    // end within the 3x4 matrix, even at the end of a palette.
    const auto xy = vld4_f32(bone.m);
    const auto zz = vld4_dup_f32(bone.m+8);
    return {vcombine_f32(xy.val[0], zz.val[0]), vcombine_f32(xy.val[1], zz.val[1]),
            vcombine_f32(xy.val[2], zz.val[2]), vcombine_f32(xy.val[3], zz.val[3])};
}

inline float32x4_t rotate(const Columns &bone, float32x4_t v)
{
    const auto x = vmulq_lane_f32(bone.x, vget_low_f32(v), 0);
    const auto y = vmulq_lane_f32(bone.y, vget_low_f32(v), 1);
    const auto z = vmulq_lane_f32(bone.z, vget_high_f32(v), 0);
    return vaddq_f32(vaddq_f32(x, y), z);
}

inline void store(Vertex &out, float32x4_t p, float32x4_t n)
{
    vst1_u8(reinterpret_cast<std::uint8_t *>(&out), vreinterpret_u8_f32(vget_low_f32(p)));
    vst1_lane_f32(&out.z, vget_high_f32(p), 0);

    // Reduce (x² + y²) + z² in registers. Keep the original order, VFP
    // square root and divide, zero-normal guard and truncation toward zero.
    const auto sq = vmulq_f32(n, n);
    const auto xy = vpadd_f32(vget_low_f32(sq), vget_low_f32(sq));
    const float length = std::sqrt(vget_lane_f32(vadd_f32(xy, vget_high_f32(sq)), 0));
    const auto scaled = vmulq_n_f32(n, 127.f / std::max(.001f, length));
    const auto clamped = vmaxq_f32(vdupq_n_f32(-127.f), vminq_f32(scaled, vdupq_n_f32(127.f)));
    const auto half = vmovn_s32(vcvtq_s32_f32(clamped));
    const auto bytes = vmovn_s16(vcombine_s16(half, half));
    vst1_lane_s8(&out.nx, bytes, 0);
    vst1_lane_s8(&out.ny, bytes, 1);
    vst1_lane_s8(&out.nz, bytes, 2);
}

template<unsigned lane>
inline void accumulate(const Skin &s, const Columns *columns, unsigned count,
                       float32x4_t factors, float32x4_t point, float32x4_t normal,
                       float32x4_t &p, float32x4_t &n)
{
    if (!s.weight[lane] || s.bone[lane] >= count) return;
    const auto &bone = columns[s.bone[lane]];
    // ARMv7 lane indices are immediate operands. Keep all factors in one
    // vector through the four ordered bone contributions.
    const auto pair = lane < 2 ? vget_low_f32(factors) : vget_high_f32(factors);
    const auto position = vaddq_f32(rotate(bone, point), bone.translation);
    p = vaddq_f32(p, vmulq_lane_f32(position, pair, lane % 2));
    n = vaddq_f32(n, vmulq_lane_f32(rotate(bone, normal), pair, lane % 2));
}
} // namespace

template<class Point>
static void transform(const Point *bind, const Skin *weights, Vertex *result, unsigned count,
                      const Palette *pose, unsigned boneCount, const std::uint8_t *ids, unsigned used)
{
    static_assert(offsetof(Point, nx) == 20 && sizeof(Point) == 24);
    static_assert(offsetof(Skin, weight) == 4 && sizeof(Skin) == 8);
    alignas(16) Columns columns[256]; // one entry per possible byte bone ID
    if constexpr (std::is_same_v<Point, Vertex>) {
        for (unsigned i = 0; i < boneCount; ++i) columns[i] = transpose(pose[i]);
    } else {
        // Assign recorded every nonzero influence before the original
        // weights were released. Preserve the original byte index space.
        for (unsigned i = 0; i < used; ++i) {
            const auto id = ids[i];
            if (id < boneCount) columns[id] = transpose(pose[id]);
        }
    }

    for (unsigned i = 0; i < count; ++i) {
        const auto *bytes = reinterpret_cast<const std::uint8_t *>(bind+i);
        const auto point = vreinterpretq_f32_u8(vld1q_u8(bytes));
        const auto packed = vreinterpret_s8_u8(vld1_u8(bytes+16));
        const auto normal = vcvtq_f32_s32(vmovl_s16(vget_high_s16(vmovl_s8(packed))));
        const auto &s = [&]() -> const Skin & {
            if constexpr (std::is_same_v<Point, Vertex>) return weights[i];
            else return bind[i].skin;
        }();
        const auto zero = vdupq_n_f32(0);
        auto p = zero, n = zero;
        if (s.weight[0] == 255 && s.bone[0] < boneCount) {
            // The validated weights sum to 255. A rigid vertex has no
            // subsequent influences or division by 255 to evaluate.
            const auto &bone = columns[s.bone[0]];
            p = vaddq_f32(zero, vaddq_f32(rotate(bone, point), bone.translation));
            n = vaddq_f32(zero, rotate(bone, normal));
        } else {
            const auto lanes = vmovl_u8(vld1_u8(reinterpret_cast<const std::uint8_t *>(&s)));
            const auto raw = vcvtq_f32_u32(vmovl_u16(vget_high_u16(lanes)));
            const auto factors = vmulq_n_f32(raw, 1.f/255);
            accumulate<0>(s, columns, boneCount, factors, point, normal, p, n);
            accumulate<1>(s, columns, boneCount, factors, point, normal, p, n);
            accumulate<2>(s, columns, boneCount, factors, point, normal, p, n);
            accumulate<3>(s, columns, boneCount, factors, point, normal, p, n);
        }
        store(result[i], p, n);
    }
}

void applyNeon(const Vertex *bind, const Skin *weights, Vertex *result, unsigned count,
               const Palette *pose, unsigned boneCount)
{
    transform(bind, weights, result, count, pose, boneCount, nullptr, 0);
}

void applyCompiledNeon(const detail::Point *bind, Vertex *result, unsigned count, const Palette *pose,
                       unsigned boneCount, const std::vector<std::uint8_t> &used)
{
    transform(bind, nullptr, result, count, pose, boneCount, used.data(), unsigned(used.size()));
}
} // namespace dao::vita::skinning
