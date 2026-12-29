#include "skinning.h"
#include <arm_neon.h>
#include <algorithm>
#include <cmath>
#include <cstddef>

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
    const auto xy = vtrnq_f32(vld1q_f32(bone.m), vld1q_f32(bone.m+4));
    const auto last = vld1q_f32(bone.m+8);
    const auto zz = vtrnq_f32(last, last);
    return {vcombine_f32(vget_low_f32(xy.val[0]), vget_low_f32(zz.val[0])),
            vcombine_f32(vget_low_f32(xy.val[1]), vget_low_f32(zz.val[1])),
            vcombine_f32(vget_high_f32(xy.val[0]), vget_high_f32(zz.val[0])),
            vcombine_f32(vget_high_f32(xy.val[1]), vget_high_f32(zz.val[1]))};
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
    out.x = vgetq_lane_f32(p, 0);
    out.y = vgetq_lane_f32(p, 1);
    out.z = vgetq_lane_f32(p, 2);

    // Preserve the original order, exact VFP square root and divide,
    // including the zero-normal guard and truncation towards zero.
    const auto sq = vmulq_f32(n, n);
    const float length = std::sqrt(vgetq_lane_f32(sq, 0) + vgetq_lane_f32(sq, 1) + vgetq_lane_f32(sq, 2));
    const auto scaled = vmulq_n_f32(n, 127.f / std::max(.001f, length));
    const auto clamped = vmaxq_f32(vdupq_n_f32(-127.f), vminq_f32(scaled, vdupq_n_f32(127.f)));
    const auto normal = vcvtq_s32_f32(clamped);
    out.nx = std::int8_t(vgetq_lane_s32(normal, 0));
    out.ny = std::int8_t(vgetq_lane_s32(normal, 1));
    out.nz = std::int8_t(vgetq_lane_s32(normal, 2));
}
} // namespace

void applyNeon(const Vertex *bind, const Skin *weights, Vertex *result, unsigned count,
               const Palette *pose, unsigned boneCount)
{
    static_assert(offsetof(Vertex, rgba) == 12 && offsetof(Vertex, nx) == 20 && sizeof(Vertex) == 24);
    alignas(16) Columns columns[256]; // one entry per possible byte bone ID
    for (unsigned i = 0; i < boneCount; ++i) columns[i] = transpose(pose[i]);

    for (unsigned i = 0; i < count; ++i) {
        const auto *bytes = reinterpret_cast<const std::uint8_t *>(bind+i);
        const auto point = vreinterpretq_f32_u8(vld1q_u8(bytes));
        const auto packed = vreinterpret_s8_u8(vld1_u8(bytes+16));
        const auto normal = vcvtq_f32_s32(vmovl_s16(vget_high_s16(vmovl_s8(packed))));
        const auto &s = weights[i];
        const auto zero = vdupq_n_f32(0);
        auto p = zero, n = zero;
        if (s.weight[0] == 255 && s.bone[0] < boneCount) {
            // The validated weights sum to 255. A rigid vertex has no
            // subsequent influences or division by 255 to evaluate.
            const auto &bone = columns[s.bone[0]];
            p = vaddq_f32(zero, vaddq_f32(rotate(bone, point), bone.translation));
            n = vaddq_f32(zero, rotate(bone, normal));
        } else {
            for (unsigned w = 0; w < 4; ++w) {
                if (!s.weight[w] || s.bone[w] >= boneCount) continue;
                const auto &bone = columns[s.bone[w]];
                const float factor = s.weight[w] * (1.f / 255);
                const auto position = vaddq_f32(rotate(bone, point), bone.translation);
                p = vaddq_f32(p, vmulq_n_f32(position, factor));
                n = vaddq_f32(n, vmulq_n_f32(rotate(bone, normal), factor));
            }
        }
        store(result[i], p, n);
    }
}
} // namespace dao::vita::skinning
