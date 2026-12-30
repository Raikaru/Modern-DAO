#pragma once

#include "inventory.h"

namespace dao::vita::campaign {
// Weapon animation events change the two attachments independently.
struct HandPosture {
    bool main{}, off{};
    bool event(int type); // True when the event was an equip or sheathe cue.
    bool drawn(const AttackSetup &) const;
};

struct WeaponPlayback {
    int combatState{};
    bool drawn{}, drawing{}, sheathing{}; // Positive weights for overlays 108 and 109.
    std::function<bool(int)> hasAnimation;
};

struct WeaponAction {
    // Apply these immediately. A primary animation changes drawn state
    // through its own cue events, not when the request is submitted.
    std::optional<bool> drawn, combatTrees;
    std::optional<SavedSubAction> play;
    bool clearTemporaryTrees{}; // Stage 5 after the primary clip finishes.
};

// Type 39 consists of a wait followed by a draw/sheath decision. Use
// the live hand and movement state after the delay has expired.
std::vector<SavedSubAction> beginWeaponAction(const ActorCommand &);
WeaponAction resolveWeaponAction(const SavedSubAction &, const WeaponPlayback &);
} // namespace dao::vita::campaign
