#pragma once
#include <array>
#include <memory>

namespace dao { namespace port { namespace vegetation {
using Vector = std::array<float, 3>;
using Matrix = std::array<float, 16>;

// Per-view level of detail. A disabled branch or leaf uses level -1.
// Both scalar and batched providers produce these values in instance order.
struct Detail
{
    int branchLod = -1;
    float branchAlpha = -1;
    int frondLod = -1;
    float frondAlpha = -1;
    int leafLod0 = -1, leafLod1 = -1;
    float leafAlpha0 = -1, leafAlpha1 = -1, billboardFade = 0;
};

struct TreeToken;
using TreeRef = TreeToken *;
template <class Instance>
struct DetailRequest
{
    TreeRef model;
    float level;
    Detail values;
    Instance *instance;
};

struct Camera
{
    Vector position{};
    Vector direction{};
};
struct Angles
{
    float azimuth, pitch;
};
struct Wind
{
    std::array<Matrix, 7> matrices{};
    std::array<float, 20> rock{};
    std::array<float, 20> rustle{};
    float strength = 0.0f;

    Wind() noexcept
    {
        for (auto &matrix : matrices)
            matrix[0] = matrix[5] = matrix[10] = matrix[15] = 1.0f;
    }
};

class View
{
  public:
    virtual ~View() = default;
    virtual Camera camera() const = 0;
    virtual void camera(const Camera &state) = 0;
    virtual Angles angles() const = 0;
};

class WindSource
{
  public:
    virtual ~WindSource() = default;
    virtual bool loadProfile() = 0;
    virtual void setDirection(float strength, const Vector &direction) = 0;
    virtual void setGust(float minimum, float maximum, float frequency, float shortest, float longest) = 0;
    virtual unsigned matrixCount() const = 0;
    virtual unsigned leafAngleCount() const = 0;
    virtual void copyMatrices(Wind &result) const = 0;
    virtual Wind sample(float time, const Vector &direction) = 0;
};
using WindOwner = std::unique_ptr<WindSource>;
}}} // namespace dao::port::vegetation
