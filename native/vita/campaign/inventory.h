#pragma once

#include "item.h"
#include "combat.h"
#include <map>
#include <string_view>

namespace dao::vita::campaign {
struct Snapshot;
class Worksheets;
struct ItemTraits {
    std::uint8_t unique{};
    bool stealable{};
    int materialProgression{};
    std::optional<bool> hasRunes;
};
struct InventoryItem : Object {
    std::string resource;
    unsigned nameId{~0u};
    std::string nameOverride;
    int base{}, stack{1}, maximum{}, ability{}, material{};
    bool plot{}, damaged{}, droppable{}, indestructible{};
    std::optional<ItemTraits> traits;
    int quantity() const { return maximum > 1 ? stack : 1; }
    float stat(const Worksheets &, int statId) const;
};
struct WornItem {
    unsigned id, slot, set;
};
// SavegameCurrentActionQueue and SavegameCommandList are separate in the
// PC save. The current command is never counted in GetCommandQueueSize.
struct SavedSubAction : ActionData {
    int type{};
    bool uninterruptible{};
    unsigned interruptable{};
    int elapsedMs{}, lastTimeIndex{}, durationMs{}, startDelayMs{};
};
struct SavedOrders {
    std::optional<ActorCommand> current;
    std::vector<ActorCommand> pending;
    std::optional<std::vector<SavedSubAction>> subactions;
};
struct TacticEntry {
    bool enabled{};
    int target{}, condition{}, command{}, parameter{};
    unsigned targetObject{~0u}, conditionObject{~0u};
    std::string itemTag;
};
struct SavedTactics {
    bool enabled{};
    std::vector<TacticEntry> entries;
};
struct ItemHolder {
    int type{}; // ScriptConst::OBJECT_TYPE_*
    unsigned shared{~0u}, activeSet{};
    std::vector<WornItem> equipped;
    std::vector<unsigned> backpack, plot;
    int capacity{-1};
    std::optional<std::string> eventScript;
    std::vector<int> disabledEvents;
    std::optional<std::array<float,4>> orientation;
    // Set only when the creature template was available at conversion.
    std::optional<int> combatantType;
    std::optional<int> rank;
    std::optional<std::map<int,int>> classRanks;
    std::optional<SavedOrders> orders;
    unsigned nameId{~0u};
    std::string nameOverride;
    std::optional<bool> plotObject;
    std::optional<int> packageAI;
    std::optional<float> gore;
    // An empty, disabled table represents a known actor without tactics.
    // An absent field means the older collector did not record this data.
    std::optional<SavedTactics> tactics;
    std::optional<bool> templateWeaponsDrawn;
};

struct Inventory {
    unsigned module{~0u}, area{~0u}, party{~0u};
    std::map<unsigned, ItemHolder> holders;
    std::map<unsigned, InventoryItem> items;

    const InventoryItem *find(unsigned id) const;
    std::vector<unsigned> list(unsigned owner, int mode, int base, std::string_view tag,
                               bool backpackOnly) const;
    unsigned first(unsigned owner, std::string_view tag) const;
    int count(unsigned owner, std::string_view tag) const;
    unsigned equipped(unsigned owner, unsigned slot, unsigned set = ~0u) const;
    void validate() const;
    void validateParty(const Snapshot &) const;
    void validateChanges(const std::vector<std::pair<unsigned,bool>> &changes,
                         const std::vector<std::pair<unsigned,int>> &capacities) const;
    void apply(const std::vector<std::pair<unsigned,bool>> &changes,
               const std::vector<std::pair<unsigned,int>> &capacities = {});
};
} // namespace dao::vita::campaign
