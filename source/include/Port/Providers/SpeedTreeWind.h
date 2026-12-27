#pragma once
#include "Port/Vegetation.h"
#include "CSpeedWind.h"
#include <algorithm>

namespace dao { namespace port { namespace vegetation {
class SpeedTreeWind final : public WindSource
{
    CSpeedWind wind;

  public:
    bool loadProfile() override
    {
        // The legacy loader takes writable bytes. Use a fresh copy for each slot.
        char profile[] =
            "NumWindMatricesAndLeafAngles 6 8 \n"
            "WindResponseAndLimit 0.4 0.01\n"
            "MaxBendAngle 35\n"
            "BranchExponent 2\n"
            "LeafExponent 2\n"
            "GustStrengthMinMax 0.25 1\n"
            "GustDurationMinMax 2 5\n"
            "GustFrequency 0.00166667\n"
            "BranchOscillationX_LaLsHaHs 0.3 3 6 3\n"
            "BranchOscillationY_LaLsHaHs 0.1 4 8 4\n"
            "LeafRocking_LaLsHaHs 1 2 2 10\n"
            "LeafRustling_LaLsHaHs 3 1 2 20\n";
        return wind.Load(profile, static_cast<unsigned>(sizeof(profile) - 1));
    }
    void setDirection(float strength, const Vector &direction) override
    {
        wind.SetWindStrengthAndDirection(strength, direction[0], direction[1], direction[2]);
    }
    void setGust(float minimum, float maximum, float frequency, float shortest, float longest) override
    {
        wind.SetGusting(minimum, maximum, frequency, shortest, longest);
    }
    unsigned matrixCount() const override { return wind.GetNumWindMatrices(); }
    unsigned leafAngleCount() const override { return wind.GetNumLeafAngleMatrices(); }
    void copyMatrices(Wind &result) const override
    {
        const auto matrices = wind.GetNumWindMatrices();
        for (unsigned i = 0; i < matrices && i < result.matrices.size(); ++i)
        {
            const auto *matrix = wind.GetWindMatrix(i);
            if (matrix)
                std::copy_n(matrix, 16, result.matrices[i].begin());
        }
    }
    Wind sample(float time, const Vector &direction) override
    {
        wind.Advance(time, true, false, direction[0], direction[1], direction[2]);
        Wind result;
        copyMatrices(result);
        const auto leaves = wind.GetNumLeafAngleMatrices();
        if (leaves && leaves <= result.rock.size())
        {
            if (!wind.GetRockAngles(result.rock.data()))
                result.rock.fill(0.0f);
            if (!wind.GetRustleAngles(result.rustle.data()))
                result.rustle.fill(0.0f);
        }
        result.strength = wind.GetFinalStrength();
        return result;
    }
};

inline WindOwner createWind()
{
    return std::make_unique<SpeedTreeWind>();
}
}}} // namespace dao::port::vegetation
