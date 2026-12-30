#pragma once

#include "item.h"
#include "approval.h"
#include "combat.h"
#include <functional>
#include <map>
#include <string_view>

namespace dao::vita::campaign {
struct Snapshot;
struct AreaContext;
struct AreaEffects;
class Worksheets;
struct ItemTraits {
    std::uint8_t unique{};
    bool stealable{};
    int materialProgression{};
    std::optional<bool> hasRunes;
};
// Complete this aggregate before optional checks its construction traits.
// Clang with libstdc++ can cache a false trait for a nested type with
// default member initializers while its enclosing class is incomplete.
struct InventoryGrouping {
    bool irremovable{}, infinite{};
    std::vector<std::pair<int,int>> properties;
};
struct InventoryItem : Object {
    std::string resource;
    unsigned nameId{~0u};
    std::string nameOverride;
    int base{}, stack{1}, maximum{}, ability{}, material{};
    bool plot{}, damaged{}, droppable{}, indestructible{};
    std::optional<ItemTraits> traits;
    using Grouping = InventoryGrouping;
    std::optional<Grouping> grouping;
    struct Price {
        int base, current;
    };
    std::optional<Price> price;
    int quantity() const { return maximum > 1 ? stack : 1; }
    float stat(const Worksheets &, int statId) const;
    void applyStats(const AreaContext &,AreaEffects &,unsigned owner,float scale) const;
    int calculateCost(const Worksheets &, int materialType) const;
};
struct WornItem {
    unsigned id, slot, set;
    bool operator==(const WornItem &other) const
    {
        return id == other.id && slot == other.slot && set == other.set;
    }
};
// CCItem::ApplyProperty parameters are captured before invoking actor
// scripts. A nested script may grant items and invalidate inventory views.
struct EquipmentEffect {
    int type;
    std::array<int,2> integers;
    std::array<float,2> floats;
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
    // Created at run time. Older DVO packs carry rows but no preset list.
    std::vector<int> presetIds;
    std::optional<int> preset;
    static SavedTactics initial();
    void resize(unsigned count);
    bool resetPreset(int id);
    void setEntry(const Worksheets &, const Actor &, const Inventory &, unsigned index,
                  const TacticEntry &);
};
struct RoamState {
    ScriptVector center;
    float radius{};
    unsigned timerMs{};
    bool returning{};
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
    bool noPermanentDeath{}; // Distinct from damage immunity and party-pool membership.
    bool pooledCreature{};   // Recycled encounter creature, not a follower-pool entry.
    bool itemsScaled{};
    bool statue{};
    bool controllable{true};
    int money{};
    unsigned bodyBagId{~0u};
    int treasureCategory{};
    RoamState roam;
};

// Script changes copy only affected items and the ID lists that change
// order. The original records remain untouched until dispatch succeeds.
class InventoryChanges {
    friend struct Inventory;
    struct Edit {
        int material, stack;
        InventoryItem next;
        bool droppable, erased{}, created{};
    };
    struct Bag {
        unsigned owner;
        bool plot;
        std::vector<unsigned> original, next;
    };
    struct Equipment {
        unsigned owner, activeSet;
        bool wasScaled, scaled;
        std::vector<WornItem> original, next;
    };
    std::vector<Edit> edits;
    std::vector<Bag> bags;
    std::vector<Equipment> equipment;
    Equipment &editEquipment(unsigned owner,const ItemHolder &);
    Edit &edit(const InventoryItem &);
    std::vector<unsigned> &editBag(unsigned owner,bool plot,const std::vector<unsigned> &);
public:
    bool empty() const { return edits.empty() && equipment.empty(); }
    std::vector<unsigned> addedItems() const;
    std::vector<unsigned> removedItems() const;
    const std::vector<unsigned> &contents(unsigned owner,bool plot,const ItemHolder &) const;
    const std::vector<WornItem> &worn(unsigned owner,const ItemHolder &) const;
};
struct InventoryRemoval {
    unsigned owner, item;
    int count;
    bool split;
};

struct Inventory {
    unsigned module{~0u}, area{~0u}, party{~0u};
    std::map<unsigned, ItemHolder> holders;
    std::map<unsigned, InventoryItem> items;
    // DVT only. Saved creatures stay in the snapshot and DVO format.
    std::map<unsigned, Actor> templateActors;
    std::map<unsigned, FollowerApproval> approvals;

    const InventoryItem *find(unsigned id,const InventoryChanges * = nullptr) const;
    std::vector<unsigned> list(unsigned owner, int mode, int base, std::string_view tag,
                               bool backpackOnly,const InventoryChanges * = nullptr) const;
    unsigned first(unsigned owner, std::string_view tag,const InventoryChanges * = nullptr) const;
    int count(unsigned owner, std::string_view tag,const InventoryChanges * = nullptr) const;
    bool hasDroppable(unsigned owner,const InventoryChanges * = nullptr) const;
    // CREATEITEMONOBJECT allows script grants above the ordinary bag
    // limit. Return the stack which received the last unit.
    unsigned insert(unsigned owner, InventoryItem value, InventoryChanges &,
                    const std::vector<std::pair<unsigned,bool>> &flags = {}) const;
    void setDroppable(unsigned id,bool value,InventoryChanges &) const;
    void setMaterial(unsigned id,int value,InventoryChanges &,
                     const std::vector<std::pair<unsigned,bool>> &flags = {},
                     const Worksheets *rules = nullptr) const;
    std::vector<InventoryRemoval> removeByTag(unsigned owner,std::string_view tag,int count,
                                               InventoryChanges &) const;
    unsigned equipped(unsigned owner, unsigned slot, unsigned set = ~0u,
                      const InventoryChanges * = nullptr) const;
    std::optional<WornItem> equip(unsigned owner, unsigned id, int slot, int set,
                                  const AreaContext &, AreaEffects &, InventoryChanges &,
                                  std::vector<EquipmentEffect> &) const;
    // Equipment removal callbacks run with the slot empty and before
    // the item appears in the destination backpack.
    bool unequip(unsigned owner,unsigned id,const AreaContext &,AreaEffects &,InventoryChanges &,
                 const std::function<void(WornItem)> &onRemoved) const;
    void scaleEquipment(unsigned owner, int level, unsigned areaRow, const AreaContext &,
                        AreaEffects &, InventoryChanges &) const;
    void validate() const;
    void validateParty(const Snapshot &) const;
    void validateChanges(const std::vector<std::pair<unsigned,bool>> &changes,
                         const std::vector<std::pair<unsigned,int>> &capacities,
                         const InventoryChanges & = {}) const;
    void apply(const std::vector<std::pair<unsigned,bool>> &changes,
               const std::vector<std::pair<unsigned,int>> &capacities = {},
               const InventoryChanges & = {});
};
} // namespace dao::vita::campaign
