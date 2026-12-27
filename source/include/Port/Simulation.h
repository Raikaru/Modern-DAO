#pragma once
#include <array>

namespace dao { namespace port { namespace simulation {
using Vector = std::array<float, 3>;
static_assert(sizeof(Vector) == 3 * sizeof(float), "Contact vectors are three floats");

enum class Lock { None, ManagerAndScene, Scene };
struct Step
{
    Lock lock;
    float seconds;
    float carry;
};

// In accumulated mode the old engine waits for strictly more than one
// interval, caps the submitted time at 100 ms, and discards the remainder.
constexpr Step plan(float dt, float carry, bool accumulated, bool paused) noexcept
{
    if (!accumulated)
        return {Lock::ManagerAndScene, paused ? 0.0f : dt > 1.0f ? 1.0f : dt, carry};
    const float total = carry + dt;
    if (paused)
        return {Lock::ManagerAndScene, 0.0f, 0.0f};
    if (total > 0.1f)
        return {Lock::Scene, 0.1f, 0.0f};
    if (total > 0.01666666753590107f)
        return {Lock::Scene, total, 0.0f};
    return {Lock::None, 0.0f, total};
}

class Simulation
{
  public:
    virtual ~Simulation() = default;
    virtual void configure(float step, int maxIterations, bool variable) = 0;
    virtual void submit(float seconds) = 0;
    virtual unsigned finish() = 0;
};

// Ownership and locking stay on the game side. No vendor callback sees the
// carry cleared until the submission is complete.
template <class LockBoth, class LockScene>
bool run(Simulation &simulation, float dt, bool accumulated, bool paused, float &carry,
         LockBoth lockBoth, LockScene lockScene)
{
    const auto step = plan(dt, carry, accumulated, paused);
    if (step.lock == Lock::None)
    {
        carry = step.carry;
        return false;
    }
    if (accumulated)
        carry += dt;
    if (step.lock == Lock::ManagerAndScene)
        lockBoth();
    else
        lockScene();
    simulation.submit(step.seconds);
    if (accumulated)
        carry = step.carry;
    return true;
}
}}} // namespace dao::port::simulation
