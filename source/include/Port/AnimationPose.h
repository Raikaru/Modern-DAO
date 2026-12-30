#pragma once
#include "Port/MatrixProduct.h"

namespace dao::port
{
#if defined(DAO_POSE_SSE)
// Multiplying a normal number by 1 and adding signed zeros leaves it
// unchanged. Keep the arithmetic path for negative zero, subnormals and
// non-finite values to preserve the signs and rounding of the full product.
inline __m128i exceptionalPoseLanes(PoseRow v)
{
    const auto bits = _mm_castps_si128(v);
    const auto mask = _mm_set1_epi32(0x7f800000);
    const auto exponent = _mm_and_si128(bits, mask);
    const auto zero = _mm_setzero_si128();
    const auto special = _mm_or_si128(_mm_cmpeq_epi32(exponent, zero), _mm_cmpeq_epi32(exponent, mask));
    return _mm_andnot_si128(_mm_cmpeq_epi32(bits, zero), special);
}
#endif

// The Hamilton product runs in four lanes, keeping the original term order
// w, x, y, z for each component. The sign masks encode the three subtractions
// in the scalar part and the cross product in the vector part.
inline PoseRow hamiltonProduct(PoseRow a, PoseRow b)
{
#if defined(DAO_POSE_SSE)
    auto result = _mm_mul_ps(_mm_shuffle_ps(a, a, 0xff), b);
    auto x = _mm_mul_ps(_mm_shuffle_ps(a, a, 0x00), _mm_shuffle_ps(b, b, _MM_SHUFFLE(0, 1, 2, 3)));
    auto y = _mm_mul_ps(_mm_shuffle_ps(a, a, 0x55), _mm_shuffle_ps(b, b, _MM_SHUFFLE(1, 0, 3, 2)));
    auto z = _mm_mul_ps(_mm_shuffle_ps(a, a, 0xaa), _mm_shuffle_ps(b, b, _MM_SHUFFLE(2, 3, 0, 1)));
    result = _mm_add_ps(result, _mm_xor_ps(x, _mm_setr_ps(0.f, -0.f, 0.f, -0.f)));
    result = _mm_add_ps(result, _mm_xor_ps(y, _mm_setr_ps(0.f, 0.f, -0.f, -0.f)));
    return _mm_add_ps(result, _mm_xor_ps(z, _mm_setr_ps(-0.f, 0.f, 0.f, -0.f)));
#elif defined(DAO_POSE_NEON)
    auto flip = [](PoseRow v, uint32x4_t signs) {
        return vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(v), signs));
    };
    constexpr unsigned sign = 0x80000000u;
    const auto low = vget_low_f32(a);
    const auto high = vget_high_f32(a);
    const auto swapped = vextq_f32(b, b, 2);
    const auto x = vmulq_lane_f32(vrev64q_f32(swapped), low, 0);
    const auto y = vmulq_lane_f32(swapped, low, 1);
    const auto z = vmulq_lane_f32(vrev64q_f32(b), high, 0);
    auto result = vmulq_lane_f32(b, high, 1);
    result = vaddq_f32(result, flip(x, uint32x4_t{0, sign, 0, sign}));
    result = vaddq_f32(result, flip(y, uint32x4_t{0, 0, sign, sign}));
    return vaddq_f32(result, flip(z, uint32x4_t{sign, 0, 0, sign}));
#else
    const auto &l = a.values;
    const auto &r = b.values;
    return poseRow(l[3] * r[0] + l[0] * r[3] + l[1] * r[2] - l[2] * r[1],
                   l[3] * r[1] - l[0] * r[2] + l[1] * r[3] + l[2] * r[0],
                   l[3] * r[2] + l[0] * r[1] - l[1] * r[0] + l[2] * r[3],
                   l[3] * r[3] - l[0] * r[0] - l[1] * r[1] - l[2] * r[2]);
#endif
}

inline PoseRow composeRotation(PoseRow a, PoseRow b)
{
#if defined(DAO_POSE_SSE)
    if (_mm_movemask_ps(_mm_cmpeq_ps(a, _mm_setr_ps(0.f, 0.f, 0.f, 1.f))) == 15 &&
        !_mm_movemask_epi8(exceptionalPoseLanes(b)))
        return b;
#endif
    return hamiltonProduct(a, b);
}

// The right factor has just four non-zero entries. Each omitted product
// is a signed zero for finite inputs. Their sum is -0 only if the other
// three source components are negative. Preserve that sign, including
// reflected poses, and use the full product for non-finite inputs.
inline void scalePose(PoseRow *world, const PoseRow *pose, float x, float y, float z)
{
#if defined(DAO_POSE_SSE)
    const auto scale = _mm_setr_ps(x, y, z, 1.f);
    if (_mm_movemask_ps(_mm_cmpeq_ps(scale, _mm_set1_ps(1.f))) == 15)
    {
        const auto top = _mm_or_si128(exceptionalPoseLanes(pose[0]), exceptionalPoseLanes(pose[1]));
        const auto bottom = _mm_or_si128(exceptionalPoseLanes(pose[2]), exceptionalPoseLanes(pose[3]));
        if (!_mm_movemask_epi8(_mm_or_si128(top, bottom)))
        {
            for (int i = 0; i < 4; ++i)
                world[i] = pose[i];
            return;
        }
    }
    const auto sign = _mm_set1_ps(-0.f);
    const auto exponent = _mm_castsi128_ps(_mm_set1_epi32(0x7f800000));
    auto valid = _mm_cmplt_ps(_mm_andnot_ps(sign, pose[0]), exponent);
    for (int i = 1; i < 4; ++i)
        valid = _mm_and_ps(valid, _mm_cmplt_ps(_mm_andnot_ps(sign, pose[i]), exponent));
    if (_mm_movemask_ps(valid) != 15)
    {
        const PoseRow full[] = {_mm_setr_ps(x, 0, 0, 0), _mm_setr_ps(0, y, 0, 0),
                               _mm_setr_ps(0, 0, z, 0), _mm_setr_ps(0, 0, 0, 1)};
        multiplyRows(world, pose, full);
        return;
    }
    for (int i = 0; i < 4; ++i)
    {
        auto v = pose[i];
        auto other = _mm_and_ps(_mm_shuffle_ps(v, v, 0x39), _mm_shuffle_ps(v, v, 0x4e));
        auto zero = _mm_and_ps(_mm_and_ps(other, _mm_shuffle_ps(v, v, 0x93)), sign);
        world[i] = _mm_add_ps(_mm_mul_ps(v, scale), zero);
    }
#else
    // Keep every product on the portable paths, including signed zero.
    const PoseRow scale[] = {poseRow(x, 0, 0, 0), poseRow(0, y, 0, 0),
                             poseRow(0, 0, z, 0), poseRow(0, 0, 0, 1)};
    multiplyRows(world, pose, scale);
#endif
}
} // namespace dao::port
