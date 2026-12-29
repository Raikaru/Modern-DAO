// Compile only Box3D's four-wide solver and separating-axis routines a
// second time. Other files, including the broad phase, keep their defaults.
#include <arm_neon.h>
#include <math.h>
#include "core.h"

#if !defined(__arm__) || !defined(__ARM_NEON) || __ARM_ARCH != 7 || !defined(B3_SIMD_NONE)
#error "Expected Box3D's scalar ARMv7 configuration with this file compiled for NEON"
#endif
#undef B3_SIMD_NONE
#define B3_SIMD_NEON
#define B3_SIMD_ENABLED

// ARMv7 has scalar VFP division and square root. Preserve the original
// operations in each lane instead of using estimated reciprocals.
static inline float32x4_t daoDiv(float32x4_t a, float32x4_t b)
{
    float x[4], y[4];
    vst1q_f32(x, a);
    vst1q_f32(y, b);
    for (int i = 0; i < 4; ++i) x[i] /= y[i];
    return vld1q_f32(x);
}

static inline float32x4_t daoSqrt(float32x4_t a)
{
    float x[4];
    vst1q_f32(x, a);
    for (int i = 0; i < 4; ++i) x[i] = sqrtf(x[i]);
    return vld1q_f32(x);
}

static inline uint32_t daoMin(uint32x4_t a)
{
    const uint32x2_t pair = vmin_u32(vget_low_u32(a), vget_high_u32(a));
    return vget_lane_u32(vpmin_u32(pair, pair), 0);
}

#define vdivq_f32 daoDiv
#define vsqrtq_f32 daoSqrt
#define vminvq_u32 daoMin
#define vzip1q_f32(a, b) (vzipq_f32((a), (b)).val[0])
#define vzip2q_f32(a, b) (vzipq_f32((a), (b)).val[1])

#include "wide4.c"
