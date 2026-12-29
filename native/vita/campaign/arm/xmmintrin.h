#pragma once

// Only the two operations referenced by the script VM and Math/Vector4f.h.
// GCC and Clang lower the vector arithmetic to NEON where available, or
// individual operations on scalar targets. Never add this directory to the
// area renderer, application or desktop campaign's include path.
using __m128 = float __attribute__((vector_size(16), aligned(16)));
inline __m128 _mm_add_ps(__m128 a, __m128 b) { return a + b; }
inline __m128 _mm_sub_ps(__m128 a, __m128 b) { return a - b; }
