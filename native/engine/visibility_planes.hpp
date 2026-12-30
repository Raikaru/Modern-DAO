#pragma once
#include "Port/MatrixProduct.h"
#include <glm/glm.hpp>
#include <cstring>

namespace dao::visibility
{
// The broad phase uses a box around each sphere. Transform the planes to
// the box's local coordinates so rotations and nonuniform scale stay exact.
struct Bounds
{
    glm::mat4 transform{1.f};
    glm::vec3 center, extent;
    bool unbounded = false;
};

inline bool intersects(const Bounds &bounds, const glm::mat4 &clip)
{
    if (bounds.unbounded)
        return true;
    const auto m = glm::transpose(clip * bounds.transform);
    const glm::vec4 planes[] = {m[3] + m[0], m[3] - m[0], m[3] + m[1], m[3] - m[1], m[2], m[3] - m[2]};
    for (const auto &plane : planes)
    {
        glm::vec3 normal(plane);
        const float dist = glm::dot(normal, bounds.center) + plane.w;
        const float support = glm::dot(glm::abs(normal), bounds.extent);
        if (dist + support < -1.e-5f)
            return false;
    }
    return true;
}

inline bool intersectsPacked(const Bounds &bounds, const glm::mat4 &clip)
{
#if defined(DAO_POSE_SSE)
    if (bounds.unbounded)
        return true;
    // GLM stores columns contiguously. Treat them as rows of the transpose
    // and multiply in reverse matrix order, keeping the four terms in order.
    port::PoseRow local[4], camera[4], m[4];
    static_assert(sizeof(local) == sizeof(glm::mat4));
    std::memcpy(local, &bounds.transform, sizeof(local));
    std::memcpy(camera, &clip, sizeof(camera));
    port::multiplyRows(m, local, camera);

    // Test three planes at once in lanes 0..2. Near uses Z directly for
    // the zero-to-one depth range. The fourth lane is never a plane.
    const auto leftBottomNear = [](__m128 column) {
        return _mm_add_ps(column, _mm_shuffle_ps(column, _mm_setzero_ps(), _MM_SHUFFLE(0, 0, 3, 3)));
    };
    const auto rightTopFar = [](__m128 column) {
        return _mm_sub_ps(_mm_shuffle_ps(column, column, 0xff), column);
    };
    const auto magnitude = [](__m128 v) { return _mm_andnot_ps(_mm_set1_ps(-0.f), v); };
    const auto dot = [](__m128 x, __m128 y, __m128 z, const glm::vec3 &v) {
        const auto a = _mm_mul_ps(x, _mm_set1_ps(v.x));
        const auto b = _mm_mul_ps(y, _mm_set1_ps(v.y));
        const auto c = _mm_mul_ps(z, _mm_set1_ps(v.z));
        return _mm_add_ps(_mm_add_ps(a, b), c);
    };
    const auto outside = [&](auto plane) {
        const auto x = plane(m[0]), y = plane(m[1]), z = plane(m[2]);
        const auto dist = _mm_add_ps(dot(x, y, z, bounds.center), plane(m[3]));
        const auto support = dot(magnitude(x), magnitude(y), magnitude(z), bounds.extent);
        return _mm_cmplt_ps(_mm_add_ps(dist, support), _mm_set1_ps(-1.e-5f));
    };
    const auto rejected = _mm_or_ps(outside(leftBottomNear), outside(rightTopFar));
    return (_mm_movemask_ps(rejected) & 7) == 0;
#else
    return intersects(bounds, clip);
#endif
}
} // namespace dao::visibility
