#pragma once
#include "Port/Simulation.h"
#include <NxPhysics.h>

namespace dao { namespace port { namespace simulation {
class PhysXSimulation final : public Simulation
{
    NxScene &scene;

  public:
    explicit PhysXSimulation(NxScene &native) : scene(native) {}
    void configure(float step, int iterations, bool variable) override
    {
        scene.setTiming(step, iterations, variable ? NX_TIMESTEP_VARIABLE : NX_TIMESTEP_FIXED);
    }
    void submit(float seconds) override
    {
        scene.simulate(seconds);
        scene.flushStream();
    }
    unsigned finish() override
    {
        scene.fetchResults(NX_RIGID_BODY_FINISHED, true, nullptr);
        NxReal step{};
        NxU32 iterations{}, count{};
        NxTimeStepMethod method{};
        scene.getTiming(step, iterations, method, &count);
        return count;
    }
};
inline PhysXSimulation bind(NxScene &scene) { return PhysXSimulation(scene); }
}}} // namespace dao::port::simulation
