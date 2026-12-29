#pragma once
#include "Port/PoseRow.h"

namespace dao::port
{
// With disjoint output, keep the right matrix and partial products in
// registers. Preserve the order of all four terms, including the translation.
inline void multiplyRows(PoseRow *__restrict out, const PoseRow *left, const PoseRow *right)
{
#if defined(DAO_POSE_SSE) && defined(__AVX__)
    // Matrices need only 16-byte alignment. Copy two consecutive rows without
    // imposing stronger alignment or aliasing requirements on their storage.
    const auto r0 = _mm256_broadcast_ps(right);
    const auto r1 = _mm256_broadcast_ps(right + 1);
    const auto r2 = _mm256_broadcast_ps(right + 2);
    const auto r3 = _mm256_broadcast_ps(right + 3);
    for (int i = 0; i < 4; i += 2)
    {
        __m256 rows;
        std::memcpy(&rows, left + i, sizeof(rows));
        auto sum = _mm256_mul_ps(_mm256_permute_ps(rows, 0x00), r0);
        sum = _mm256_add_ps(_mm256_mul_ps(_mm256_permute_ps(rows, 0x55), r1), sum);
        sum = _mm256_add_ps(_mm256_mul_ps(_mm256_permute_ps(rows, 0xaa), r2), sum);
        sum = _mm256_add_ps(_mm256_mul_ps(_mm256_permute_ps(rows, 0xff), r3), sum);
        std::memcpy(out + i, &sum, sizeof(sum));
    }
#elif defined(DAO_POSE_SSE)
    for (int i = 0; i < 4; ++i)
    {
        const auto row = left[i];
        auto sum = _mm_mul_ps(_mm_shuffle_ps(row, row, 0x00), right[0]);
        sum = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(row, row, 0x55), right[1]), sum);
        sum = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(row, row, 0xaa), right[2]), sum);
        out[i] = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(row, row, 0xff), right[3]), sum);
    }
#elif defined(DAO_POSE_NEON)
    for (int i = 0; i < 4; ++i)
    {
        const auto low = vget_low_f32(left[i]);
        const auto high = vget_high_f32(left[i]);
        auto sum = vmulq_lane_f32(right[0], low, 0);
        sum = vaddq_f32(vmulq_lane_f32(right[1], low, 1), sum);
        sum = vaddq_f32(vmulq_lane_f32(right[2], high, 0), sum);
        out[i] = vaddq_f32(vmulq_lane_f32(right[3], high, 1), sum);
    }
#else
    for (int i = 0; i < 4; ++i)
    {
        for (int j = 0; j < 4; ++j)
        {
            float sum = left[i].values[0] * right[0].values[j];
            for (int k = 1; k < 4; ++k)
                sum = left[i].values[k] * right[k].values[j] + sum;
            out[i].values[j] = sum;
        }
    }
#endif
}
} // namespace dao::port
