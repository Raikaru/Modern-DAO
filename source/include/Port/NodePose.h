#pragma once
#include "Port/AnimationPose.h"

namespace dao::port
{
// Vector3f uses a four-lane register for XYZ. Its last lane is padding
// and can contain uninitialized bits. Only publish the three coordinates.
inline PoseRow sumTranslations(PoseRow animation, PoseRow rest, PoseRow facial)
{
#if defined(DAO_POSE_SSE)
    const auto xyz = _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1));
    return _mm_and_ps(_mm_add_ps(_mm_add_ps(animation, rest), facial), xyz);
#elif defined(DAO_POSE_NEON)
    return vsetq_lane_f32(0, vaddq_f32(vaddq_f32(animation, rest), facial), 3);
#else
    for (unsigned i = 0; i < 3; ++i)
        animation.values[i] = (animation.values[i] + rest.values[i]) + facial.values[i];
    animation.values[3] = 0;
    return animation;
#endif
}

// Match Matrix4x4f::FromQuaternionTranslation, including unnormalized
// quaternions and the original rounding points. The squared terms, the
// w*w - x*x difference and the yz product round to float before promotion.
inline void rotationTranslation(PoseRow *out, PoseRow orientation, PoseRow translation)
{
    float q[4], t[4];
    storePoseRow(q, orientation);
    storePoseRow(t, translation);
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z, ww = w * w;
    const double difference = ww - xx;
    const double xy = (2.0 * x) * y, xz = (2.0 * x) * z, yz = (2.0f * y) * z;
    const double xw = x * (2.0 * w), yw = y * (2.0 * w), zw = z * (2.0 * w);
    out[0] = poseRow(((xx + ww) - yy) - zz, float(xy - zw), float(xz + yw), t[0]);
    out[1] = poseRow(float(zw + xy), float((difference + yy) - zz), float(yz - xw), t[1]);
    out[2] = poseRow(float(xz - yw), float(xw + yz), float((difference - yy) + zz), t[2]);
    out[3] = poseRow(0, 0, 0, 1);
}
} // namespace dao::port
