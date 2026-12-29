#pragma once
#include <cstring>

#if !defined(DAO_POSE_FORCE_SCALAR)
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#define DAO_POSE_NEON
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#define DAO_POSE_SSE
#include <immintrin.h>
#endif
#endif

namespace dao::port
{
// Preserve the native vector type used by the desktop game. No wider
// alignment or platform-specific register layout is required for files.
#if defined(DAO_POSE_SSE)
using PoseRow = __m128;
#elif defined(DAO_POSE_NEON)
using PoseRow = float32x4_t;
#else
struct alignas(16) PoseRow
{
    float values[4];
};
#endif
static_assert(sizeof(PoseRow) == 4 * sizeof(float));

inline PoseRow loadPoseRow(const float *src)
{
    PoseRow row;
    std::memcpy(&row, src, sizeof(row));
    return row;
}

inline void storePoseRow(float *dst, PoseRow row)
{
    std::memcpy(dst, &row, sizeof(row));
}

inline PoseRow poseRow(float x, float y, float z, float w)
{
    const float values[]{x, y, z, w};
    return loadPoseRow(values);
}
} // namespace dao::port
