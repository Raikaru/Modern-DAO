#pragma once
#include <array>

namespace dao { namespace port { namespace vegetation {
using Vector = std::array<float, 3>;
using Matrix = std::array<float, 16>;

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
    virtual Wind sample(float time, const Vector &direction) = 0;
};
}}} // namespace dao::port::vegetation
