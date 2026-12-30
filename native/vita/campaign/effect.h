#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace dao::vita::campaign {
// Script-visible CGameEffect data. A setter returns a new immutable value
// with the same ID. The host owns application and simulation, so creating
// or comparing a value alone cannot change the state of a world object.
struct ScriptEffect {
    unsigned id{}, creator{~0u};
    int type{}, durationType{}, durationMs{}, elapsedMs{};
    int animation{}, animationPriority{}, flags{}, ability{};
    bool invalid{};
    std::vector<int> integers;
    std::vector<float> floats;
    std::vector<unsigned> objects;
    std::vector<std::string> strings;
};
struct EffectApplication {
    unsigned target;
    ScriptEffect effect;
};
struct EffectRemoval {
    unsigned owner, index, id;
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
// The save collector records script-visible values, not the internal
// effect-manager state needed to resume a visual effect or timed action.
struct ActiveEffects {
    unsigned module{~0u}, area{~0u}, nextId{1};
    std::map<unsigned, std::vector<ScriptEffect>> byOwner;
    void validateRemovals(const std::vector<EffectRemoval> &) const;
    void applyRemovals(const std::vector<EffectRemoval> &);
    static ActiveEffects read(const std::string &path, unsigned slot);
    static std::vector<std::uint8_t> encode(const std::vector<ActiveEffects> &);
};
} // namespace dao::vita::campaign
