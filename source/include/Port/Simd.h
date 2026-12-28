#pragma once
#include <xmmintrin.h>

// MSVC exposes named vector members. Clang uses an intrinsic vector type.
// Keep vector storage and arithmetic in registers across both compilers.
namespace dao { namespace port {
inline float *lanes(__m128 &value)
{
#if defined(_MSC_VER) && !defined(__clang__)
    return value.m128_f32;
#else
    return reinterpret_cast<float *>(&value);
#endif
}
inline const float *lanes(const __m128 &value)
{
#if defined(_MSC_VER) && !defined(__clang__)
    return value.m128_f32;
#else
    return reinterpret_cast<const float *>(&value);
#endif
}
}} // namespace dao::port
