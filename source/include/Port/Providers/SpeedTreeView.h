#pragma once
#include "Port/Vegetation.h"
#include "Port/Providers/SpeedTreeLods.h"
#include "Port/Providers/SpeedTreeWind.h"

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

inline SpeedTreeView &view()
{
    static SpeedTreeView trees;
    return trees;
}
}}} // namespace dao::port::vegetation
