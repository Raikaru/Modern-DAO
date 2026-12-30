#pragma once

#include "location.h"
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dao::vita::campaign {
// The host resolves a row on the target actor's current model. Deathblow
// cues 0x1f and 0x20 can also provide the paired actor's clip duration.
struct EffectClip {
    int milliseconds{};
    bool looping{};
    std::optional<int> partnerMs;
};
// Private CGameEffect parameters are distinct from script payloads.
// Missing engine data in older replay packs is not a known empty array.
struct EffectEngineData {
    std::vector<int> integers;
    std::vector<std::uint8_t> flags;
    std::vector<float> floats;
    bool flag(unsigned i) const { return i < flags.size() && flags[i] == 1; }
};
// Script-visible CGameEffect data. A setter returns a new immutable value
// with the same ID. The host owns application and simulation, so creating
// or comparing a value alone cannot change the state of a world object.
struct ScriptEffect {
    // CCItem::ApplyProperty synchronizes these effects to the worn item.
    static constexpr int equipmentDuration = 4;
    static constexpr int protectedVisualDuration = 5;
    static bool visualDuration(int duration) { return (duration>=1 && duration<=3) || duration==protectedVisualDuration; }
    static constexpr int abilityUpkeep = 0x3f8;
    // ApplyParalyze disables the eight basic actor actions and ranks
    // directly below death in EffectList::GetTopAnimationEffect.
    static constexpr int paralyze = 8;
    static constexpr int paralyzeFlags = 0xff;
    static constexpr int paralyzePriority = 998;
    bool modifiesProperty() const { return type == 0x3f4 || type == 0x422; }
    bool persistentStat() const { return modifiesProperty() || type == abilityUpkeep; }
    unsigned id{}, creator{~0u};
    int type{}, durationType{}, durationMs{}, elapsedMs{};
    int animation{}, animationPriority{}, flags{}, ability{};
    bool invalid{};
    std::vector<int> integers;
    std::vector<float> floats;
    std::vector<unsigned> objects;
    std::vector<std::string> strings;
    std::shared_ptr<const EffectEngineData> engine;
    std::vector<ScriptVector> vectors; // Area effects use 0 for position and 1 for orientation.
    // SEffectsHolder::SyncPartner uses the creator for the receiver
    // and the effect's second object parameter for its creator.
    unsigned partnerFor(unsigned owner) const
    {
        return creator != owner ? creator : objects.size() > 1 ? objects[1] : ~0u;
    }
    bool outranks(const ScriptEffect *previous) const
    {
        return !invalid && animationPriority > 0 &&
               (!previous || animationPriority >= previous->animationPriority);
    }
};
struct EffectApplication {
    unsigned target;
    ScriptEffect effect;
    bool dispatched{}; // Immediate script callbacks finished successfully.
};
struct EffectRemoval {
    unsigned owner, index, id;
    bool revival{}; // Native RemoveDeathEffects alone can end a protected death.
    bool equipment{}; // CCItem::RemoveCreatedEffects for the removed item.
};
// EffectList::CollectMatchingEffects preserves insertion order and always
// skips invalid effects on script reads. An ability ID of zero is a wildcard.
struct EffectQuery {
    int type{}, ability{}, durationType{};
    unsigned creator{~0u}, id{~0u};
    bool matches(const ScriptEffect &value) const
    {
        return !value.invalid && (!type || value.type == type) &&
               (creator == ~0u || value.creator == creator) &&
               (!ability || value.ability == ability) && (id == ~0u || value.id == id) &&
               (!durationType || value.durationType == durationType);
    }
};
struct ActiveEffects {
    unsigned module{~0u}, area{~0u}, nextId{1};
    std::map<unsigned, std::vector<ScriptEffect>> byOwner;
    const ScriptEffect *topAnimation(unsigned owner) const;
    int flags(unsigned owner) const;
    bool startHeldVisual(unsigned owner,unsigned effectId);
    float abilityUpkeepCost(unsigned owner) const;
    void validateRemovals(const std::vector<EffectRemoval> &) const;
    void applyRemovals(const std::vector<EffectRemoval> &);
    void validateChanges(const std::vector<EffectApplication> &, const std::vector<EffectRemoval> &) const;
    void applyChanges(const std::vector<EffectApplication> &, const std::vector<EffectRemoval> &);
    // The host must dispatch the returned script callbacks and commit their
    // removals. Inactive areas can suspend their actors' effect clocks.
    std::vector<EffectRemoval> advance(unsigned elapsedMs,
                                       const std::function<bool(unsigned)> &active = {});
    // Call once before the next simulation step, after all callbacks.
    // Only runtime additions can be reclaimed. Saved indices stay stable.
    void discardFinished(unsigned elapsedMs = 0);
    // CCObject::SetFadeScale multiplies independent, still-live alpha
    // modifiers. Model visibility and its own transition remain separate.
    float alpha(unsigned owner) const;
    float movementSpeedMultiplier(unsigned owner) const;
    const auto &pendingCounts() const { return appended; }
    void restorePending(const std::map<unsigned,unsigned> &counts);
    static ActiveEffects read(const std::string &path, unsigned slot);
    static std::vector<std::uint8_t> encode(const std::vector<ActiveEffects> &);
private:
    std::map<unsigned,std::size_t> appended;
};
} // namespace dao::vita::campaign
