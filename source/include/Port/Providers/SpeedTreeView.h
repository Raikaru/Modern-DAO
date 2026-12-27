#pragma once
#include "Port/Vegetation.h"
#include "Port/Providers/SpeedTreeLods.h"
#include "CSpeedWind.h"
#include <algorithm>

namespace dao { namespace port { namespace vegetation {
class SpeedTreeView final : public View
{
  public:
    Camera camera() const override
    {
        Camera state;
        CSpeedTreeRT::GetCamera(state.position.data(), state.direction.data());
        return state;
    }
    void camera(const Camera &state) override
    {
        CSpeedTreeRT::SetCamera(state.position.data(), state.direction.data());
    }
    Angles angles() const override
    {
        Angles state{};
        CSpeedTreeRT::GetCameraAngles(state.azimuth, state.pitch);
        return state;
    }
};

class SpeedTreeWind final : public WindSource
{
    CSpeedWind &wind;

  public:
    explicit SpeedTreeWind(CSpeedWind &source) : wind(source) {}
    Wind sample(float time, const Vector &direction) override
    {
        wind.Advance(time, true, false, direction[0], direction[1], direction[2]);
        Wind result;
        const auto matrices = wind.GetNumWindMatrices();
        for (unsigned i = 0; i < matrices && i < result.matrices.size(); ++i)
        {
            const auto *matrix = wind.GetWindMatrix(i);
            if (matrix)
                std::copy_n(matrix, 16, result.matrices[i].begin());
        }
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

inline SpeedTreeView &view()
{
    static SpeedTreeView trees;
    return trees;
}
inline SpeedTreeWind bind(CSpeedWind &wind) { return SpeedTreeWind(wind); }
}}} // namespace dao::port::vegetation
