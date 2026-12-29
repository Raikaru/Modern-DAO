#pragma once
#include <cstring>
#include <immintrin.h>

namespace dao::port
{
// With disjoint output, keep the right matrix and partial products in
// registers. Preserve the order of all four terms, including the translation.
inline void multiplyRows(__m128 *__restrict out, const __m128 *left, const __m128 *right)
{
#if defined(__AVX__)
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
#else
    for (int i = 0; i < 4; ++i)
    {
        const auto row = left[i];
        auto sum = _mm_mul_ps(_mm_shuffle_ps(row, row, 0x00), right[0]);
        sum = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(row, row, 0x55), right[1]), sum);
        sum = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(row, row, 0xaa), right[2]), sum);
        out[i] = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(row, row, 0xff), right[3]), sum);
    }
#endif
}
} // namespace dao::port
