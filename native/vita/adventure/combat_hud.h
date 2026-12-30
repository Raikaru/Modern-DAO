#pragma once

#include "../area/renderer.h"
#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace dao::vita::adventure {
// A read-only snapshot of the campaign, populated outside the renderer.
// Omit unreported meters by leaving their maximum at zero.
struct CombatantHud {
    std::string name;
    float health = 0, maxHealth = 0, stamina = 0, maxStamina = 0;
    bool controlled = false;
};

struct CombatHud {
    std::array<CombatantHud,4> party;
    unsigned count = 0;
    std::optional<CombatantHud> target;
    float distance = -1; // metres to the attack target, negative if unknown
};

// Append after the minimal world HUD. Coordinates are always 960 x 544.
void drawCombatHud(Frame &frame, const CombatHud &state);
void drawInteractionHud(Frame &frame, std::string_view hint);
} // namespace dao::vita::adventure
