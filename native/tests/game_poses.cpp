#include "Port/NodePose.h"
#include "Port/SkinRows.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>

#if defined(DAO_POSE_REQUIRE_NEON) && !defined(DAO_POSE_NEON)
#error The ARMv7 NEON test must use the vector backend.
#endif

using dao::port::PoseRow;
using dao::port::poseRow;

static void require(bool ok)
{
    if (!ok)
        throw std::runtime_error("Vectorized animation changed a component");
}

// Scalar oracle in the order used by Matrix4x4f::FromQuaternionTranslation.
// Exercise the complete rotation matrix before parent and scale products.
static void localTransform(PoseRow rotation, const float *q, const float *a, const float *b)
{
    const auto rest = poseRow(0.75f, -0.0625f, 0.375f, -0.0f);
    const auto translation = dao::port::sumTranslations(dao::port::loadPoseRow(a), rest, dao::port::loadPoseRow(b));
    const float t[] = {(a[0] + 0.75f) + b[0], (a[1] - 0.0625f) + b[1], (a[2] + 0.375f) + b[2], 0.f};
    require(!std::memcmp(t, &translation, sizeof(t)));
    const float sx = q[0] * q[0], sy = q[1] * q[1], sz = q[2] * q[2], sw = q[3] * q[3];
    const double w2 = q[3] * 2.0, wx = sw - sx;
    const float expected[] = {
        ((sx + sw) - sy) - sz, float(q[0] * 2.0 * q[1] - q[2] * w2), float(q[0] * 2.0 * q[2] + q[1] * w2), t[0],
        float(q[2] * w2 + q[0] * 2.0 * q[1]), float(wx + sy - sz), float(q[1] * 2.f * q[2] - q[0] * w2), t[1],
        float(q[0] * 2.0 * q[2] - q[1] * w2), float(q[0] * w2 + q[1] * 2.f * q[2]), float(wx - sy + sz), t[2],
        0, 0, 0, 1};
    PoseRow actual[4];
    dao::port::rotationTranslation(actual, rotation, translation);
    require(!std::memcmp(expected, actual, sizeof(expected)));
}

static void poses()
{
    unsigned seed = 71;
    auto sample = [&] {
        seed = seed * 1664525u + 1013904223u;
        return float(int(seed >> 9) - 4194304) / 2097152.f;
    };
    const float edges[] = {0.f, -0.f, 1.f, -1.f, 0x1p-140f, -0x1p-140f};
    for (unsigned n = 0; n < 200000; ++n)
    {
        // Include every combination of zero signs before random operands.
        float a[4], b[4], got[4];
        for (int j = 0; j < 4; ++j)
        {
            a[j] = n < 256 ? edges[(n >> j) & 1] : sample();
            b[j] = n < 256 ? edges[(n >> (j + 4)) & 1] : sample();
        }
        if (n >= 256 && n % 11 == 0)
        {
            a[0] = a[1] = a[2] = 0.f;
            a[3] = 1.f;
        }
        const float want[] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
                              a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                              a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
                              a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
        const auto rotation = dao::port::composeRotation(dao::port::loadPoseRow(a), dao::port::loadPoseRow(b));
        dao::port::storePoseRow(got, rotation);
        require(!std::memcmp(got, want, sizeof(want)));
        localTransform(rotation, want, a, b);

        PoseRow pose[4], expected[4], out[4];
        float v[16];
        for (int i = 0; i < 16; ++i)
            v[i] = (n % 2) ? sample() : edges[(n / 2 >> i) % 6];
        if (n % 517 == 0)
            v[n % 16] = std::numeric_limits<float>::infinity();
        std::memcpy(pose, v, sizeof(v));
        const float x = n % 3 ? 1.f : sample();
        const float y = n % 5 ? 1.f : sample();
        const float z = n % 7 ? 1.f : edges[n % 6];
        const PoseRow scale[] = {poseRow(x, 0, 0, 0), poseRow(0, y, 0, 0), poseRow(0, 0, z, 0),
                                 poseRow(0, 0, 0, 1)};
        dao::port::multiplyRows(expected, pose, scale);
        dao::port::scalePose(out, pose, x, y, z);
        require(!std::memcmp(out, expected, sizeof(expected)));
    }
}

// The shortcut must preserve the backend's full product, including
// signed zeros and its existing treatment of subnormal inputs.
static void identityProducts()
{
    const auto face = poseRow(0, 0, 0, 1);
    const float values[] = {0.f, -0.f, 1.f, -1.f, 0x1p-140f, -0x1p-140f,
                            std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()};
    for (auto x : values)
        for (auto y : values)
            for (auto z : values)
                for (auto w : values)
                {
                    const auto local = poseRow(x, y, z, w);
                    const auto full = dao::port::hamiltonProduct(face, local);
                    const auto actual = dao::port::composeRotation(face, local);
                    // A NaN from 0 * infinity has no specified sign.
                    float a[4], b[4];
                    dao::port::storePoseRow(a, full);
                    dao::port::storePoseRow(b, actual);
                    for (int i = 0; i < 4; ++i)
                        require((std::isnan(a[i]) && std::isnan(b[i])) ||
                                !std::memcmp(&a[i], &b[i], sizeof(float)));
                }
}

static void matrices()
{
    unsigned seed = 93;
    auto sample = [&] {
        seed = seed * 1664525u + 1013904223u;
        return float(int(seed >> 9) - 4194304) / 2097152.f;
    };
    for (int n = 0; n < 20000; ++n)
    {
        float a[4][4], b[4][4], expected[4][4];
        PoseRow left[4], right[4], result[4];
        for (int i = 0; i < 4; ++i)
        {
            for (int j = 0; j < 4; ++j)
            {
                a[i][j] = sample();
                b[i][j] = sample();
            }
            left[i] = dao::port::loadPoseRow(a[i]);
            right[i] = dao::port::loadPoseRow(b[i]);
        }
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                expected[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] +
                                 a[i][2] * b[2][j] + a[i][3] * b[3][j];
        dao::port::multiplyRows(result, left, right);
        require(!std::memcmp(expected, result, sizeof(expected)));
    }
}

// Two visible meshes can share a bone. An unseen bone may also be updated
// many times before a palette is needed. A new bind pose alone must not
// change the rows published during the last world transform.
static void palettes()
{
    dao::port::SkinRows skin;
    PoseRow model[] = {poseRow(1, 0, 0, 2), poseRow(0, 1, 0, 3), poseRow(0, 0, 1, 4),
                       poseRow(0, 0, 0, 1)};
    PoseRow bind[] = {poseRow(-2, 0, 0, 1), poseRow(0, 3, 0, -5), poseRow(0, 0, 1, 6),
                      poseRow(0, 0, 0, 1)};
    PoseRow expected[4];
    PoseRow uploaded[3];
    skin.invalidate();
    require(skin.dirty());
    std::memcpy(uploaded, skin.resolve(model, bind), sizeof(uploaded));
    require(!skin.dirty());
    dao::port::multiplyRows(expected, model, bind);
    require(!std::memcmp(uploaded, expected, sizeof(uploaded)));

    bind[1] = poseRow(1, 5, 0, 0);
    require(!std::memcmp(uploaded, skin.resolve(model, bind), sizeof(uploaded)));
    for (int i = 0; i < 20; ++i)
    {
        model[0] = poseRow(1, 0, 0, float(i));
        skin.invalidate();
    }
    require(skin.dirty());
    dao::port::multiplyRows(expected, model, bind);
    require(!std::memcmp(expected, skin.resolve(model, bind), sizeof(uploaded)));
    require(!skin.dirty());
    require(std::memcmp(expected, uploaded, sizeof(uploaded)) != 0);
    require(!std::memcmp(expected, skin.resolve(model, bind), sizeof(uploaded)));
}

int main()
{
    const auto padded = poseRow(1, 2, 3, std::numeric_limits<float>::quiet_NaN());
    const auto xyz = dao::port::sumTranslations(padded, padded, padded);
    const float expected[]{3, 6, 9, 0};
    require(!std::memcmp(&xyz, expected, sizeof(expected)));
    poses();
    identityProducts();
    matrices();
    palettes();
#if defined(DAO_POSE_NEON)
    std::puts("ARM NEON");
#elif defined(DAO_POSE_SSE) && defined(__AVX__)
    std::puts("x86 AVX");
#elif defined(DAO_POSE_SSE)
    std::puts("x86 SSE");
#else
    std::puts("Portable scalar");
#endif
    std::puts("Pose comparisons and bone palette updates passed");
}
