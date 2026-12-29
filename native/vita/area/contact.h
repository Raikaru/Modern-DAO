#pragma once

#include "../../renderer.h"
#include <array>

namespace dao::vita {
// World-space floor hit before any depth offset. Z is up. Radius is in
// metres along the surface and opacity is the center alpha in [0,1].
struct GroundContact {
    float center[3]{};
    float normal[3]{0,0,1};
    float radius = 0, opacity = 0;
};

struct GroundContacts {
    static constexpr unsigned capacity = 16;
    gfx::Matrix clip = gfx::identity; // world to clip, downward Y, depth [0,w]
    std::array<GroundContact,capacity> discs{};
    unsigned count = 0;
};
} // namespace dao::vita
