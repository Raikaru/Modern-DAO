#include "visibility_planes.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <random>

using namespace dao::visibility;
namespace
{
unsigned samples, inside;

void check(const Bounds &bounds, const glm::mat4 &clip)
{
    ++samples;
    const bool expected = intersects(bounds, clip);
    inside += expected;
    if (intersectsPacked(bounds, clip) != expected)
    {
        std::fprintf(stderr, "Visibility mismatch at sample %u\n", samples);
        std::abort();
    }
}

void boundaries()
{
    // Probe both sides of the rejection threshold on all six planes.
    // At the near plane the inside interval begins at zero.
    const glm::mat4 clip(1.f);
    constexpr float infinity = std::numeric_limits<float>::infinity();
    for (int axis = 0; axis < 3; ++axis)
        for (float sign : {-1.f, 1.f})
            for (float radius : {0.f, 0.5f, 1.f, 10.f, 255.f, 1.e5f, 1.e15f})
            {
                const float origin = axis == 2 && sign < 0 ? 0.f : 1.f;
                const float limit = sign * (origin + radius + 1.e-5f);
                Bounds box{clip, glm::vec3(0), glm::vec3(0)};
                box.extent[axis] = radius;
                for (float direction : {-infinity, infinity})
                {
                    box.center[axis] = limit;
                    for (int step = 0; step < 30; ++step)
                    {
                        check(box, clip);
                        box.center[axis] = std::nextafter(box.center[axis], direction);
                    }
                }
                box.unbounded = true;
                check(box, clip);
            }
}

void transforms()
{
    std::mt19937 random(0x2d3465U);
    auto value = [&] { return (int(random() % 8193) - 4096) * 0x1p-10f; };
    Bounds box;
    glm::mat4 clip;
    for (unsigned i = 0; i < 50000; ++i)
    {
        for (int col = 0; col < 4; ++col)
            for (int row = 0; row < 4; ++row)
            {
                box.transform[col][row] = value();
                clip[col][row] = value();
            }
        box.center = glm::vec3{value(), value(), value()};
        box.extent = glm::abs(glm::vec3{value(), value(), value()});
        check(box, clip);
        box.extent = glm::vec3(0);
        check(box, clip);
        box.center = glm::vec3(0);
        box.extent = glm::vec3(1);
        check(box, clip);
        if (i % 512 == 0)
        {
            constexpr float infinity = std::numeric_limits<float>::infinity();
            constexpr float nan = std::numeric_limits<float>::quiet_NaN();
            for (float extreme : {-0.f, infinity, -infinity, nan, 1.e-38f, 1.e38f})
            {
                box.transform[0][0] = extreme;
                check(box, clip);
                clip[1][1] = extreme;
                check(box, clip);
            }
        }
    }
}
} // namespace

int main()
{
    boundaries();
    transforms();
    std::printf("%u boxes, %u inside, %u outside\n", samples, inside, samples - inside);
    return inside == 0 || inside == samples;
}
