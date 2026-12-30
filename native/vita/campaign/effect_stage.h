#pragma once

#include "inventory.h"
#include <functional>

namespace dao::vita::campaign {
// Creature defaults come from the appearance worksheet, augmented by
// every valid effect in the list, including non-animation modifiers.
int defaultEffectFlags(const AreaContext &, unsigned owner);
int effectFlags(const AreaContext &, unsigned owner);

// AnimationStepLength follows up to five links. Deathblow cues 0x1f
// and 0x20 instead supply the additional actor-specific clip duration.
struct EffectClip {
    int milliseconds{};
    bool looping{};
    std::optional<int> partnerMs;
};
struct EffectPlayback {
    int playing{}, next{}, health{}, effectFlags{}, appearance{};
    bool visible{true};
    const Worksheets *rules{};
    std::function<std::optional<EffectClip>(int)> clip;
};
struct EffectPlay {
    int animation;
    float blend;
    bool resetSync;
    unsigned creator{~0u};
    bool snapToGround{};
    unsigned partner{~0u};
    int ability{};
};

struct EffectStage {
    enum Status { failed = -1, running = 0, complete = 1 };
    Status status{running};
    std::optional<EffectPlay> play;
    std::optional<bool> pause, manual;
    bool zeroHealth{};
    std::optional<AreaEvent> death;

    // Prepare animation and event resources before committing. A blocked
    // lookup must leave the prior stage and engine flags intact.
    void commit(SavedSubAction &, ActiveEffects &) const;
private:
    friend class EffectResolver;
    unsigned owner{~0u}, effectId{~0u};
    std::optional<SavedSubAction> updated;
    std::shared_ptr<const EffectEngineData> original;
    std::shared_ptr<EffectEngineData> engine;
};
SavedSubAction beginEffect(const ActorCommand &);
// Call on subaction 0x33 after advancing elapsedMs with the actor's timer.
EffectStage resolveEffect(unsigned owner, const SavedSubAction &, const ActiveEffects &, const EffectPlayback &);
} // namespace dao::vita::campaign
