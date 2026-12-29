#pragma once
#include "Port/MatrixProduct.h"

namespace dao::port
{
// The Hamilton product runs in four lanes, keeping the original term order
// w, x, y, z for each component. The sign masks encode the three subtractions
// in the scalar part and the cross product in the vector part.
inline __m128 composeRotation(__m128 a, __m128 b)
{
    auto result = _mm_mul_ps(_mm_shuffle_ps(a, a, 0xff), b);
    auto x = _mm_mul_ps(_mm_shuffle_ps(a, a, 0x00), _mm_shuffle_ps(b, b, _MM_SHUFFLE(0, 1, 2, 3)));
    auto y = _mm_mul_ps(_mm_shuffle_ps(a, a, 0x55), _mm_shuffle_ps(b, b, _MM_SHUFFLE(1, 0, 3, 2)));
    auto z = _mm_mul_ps(_mm_shuffle_ps(a, a, 0xaa), _mm_shuffle_ps(b, b, _MM_SHUFFLE(2, 3, 0, 1)));
    result = _mm_add_ps(result, _mm_xor_ps(x, _mm_setr_ps(0.f, -0.f, 0.f, -0.f)));
    result = _mm_add_ps(result, _mm_xor_ps(y, _mm_setr_ps(0.f, 0.f, -0.f, -0.f)));
    return _mm_add_ps(result, _mm_xor_ps(z, _mm_setr_ps(-0.f, 0.f, 0.f, -0.f)));
}

// The right factor has just four non-zero entries. Each omitted product
// is a signed zero for finite inputs. Their sum is -0 only if the other
// three source components are negative. Preserve that sign, including
// reflected poses, and use the full product for non-finite inputs.
inline void scalePose(__m128 *world, const __m128 *pose, float x, float y, float z)
{
    const auto scale = _mm_setr_ps(x, y, z, 1.f);
    const auto sign = _mm_set1_ps(-0.f);
    const auto exponent = _mm_castsi128_ps(_mm_set1_epi32(0x7f800000));
    auto valid = _mm_cmplt_ps(_mm_andnot_ps(sign, pose[0]), exponent);
    for (int i = 1; i < 4; ++i)
        valid = _mm_and_ps(valid, _mm_cmplt_ps(_mm_andnot_ps(sign, pose[i]), exponent));
    if (_mm_movemask_ps(valid) != 15)
    {
        const __m128 full[] = {_mm_setr_ps(x, 0, 0, 0), _mm_setr_ps(0, y, 0, 0),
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
}
} // namespace dao::port
