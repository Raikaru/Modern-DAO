#pragma once

#include "physics/area.h"
#include "Math/Matrix4x4f.h"
#include <cmath>
#include <stdexcept>

namespace dao::campaign {
using collision::Pose;
using collision::Vec3;

inline Vec3 vector(const float *v) { return {v[0], v[1], v[2]}; }
inline Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 scale(Vec3 a, float s) { return {a.x*s, a.y*s, a.z*s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
inline Vec3 rotate(const Pose &p, Vec3 v)
{
    return add(add(scale(p.right, v.x), scale(p.forward, v.y)), scale(p.up, v.z));
}
inline Vec3 normalized(Vec3 v)
{
    const float n = dot(v, v);
    if (!(n > 0) || !std::isfinite(n)) throw std::invalid_argument("Degenerate physics basis");
    return scale(v, 1.f / std::sqrt(n));
}

// Game transforms are row-major. The renderer can supply a scaled parent
// matrix, while rigid-body collision dimensions are authored separately.
inline Pose toPose(const float *m)
{
    const Vec3 x = normalized({m[0], m[4], m[8]});
    const Vec3 z = normalized(cross(x, {m[1], m[5], m[9]}));
    return {x, cross(z, x), z, {m[3], m[7], m[11]}};
}

inline Math::Matrix4x4f toMatrix(const Pose &pose)
{
    auto m = *Math::Matrix4x4f::GetIdentity();
    m.m00 = pose.right.x; m.m01 = pose.forward.x; m.m02 = pose.up.x; m.m03 = pose.position.x;
    m.m10 = pose.right.y; m.m11 = pose.forward.y; m.m12 = pose.up.y; m.m13 = pose.position.y;
    m.m20 = pose.right.z; m.m21 = pose.forward.z; m.m22 = pose.up.z; m.m23 = pose.position.z;
    return m;
}
} // namespace dao::campaign
