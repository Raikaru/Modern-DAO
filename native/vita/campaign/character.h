#pragma once

#include "inventory.h"
#include "progression.h"
#include <functional>

namespace dao::vita::campaign {
struct AreaContext;
struct AreaEffects;

// Mutable actor and equipment used while the original creation scripts
// are active. A dispatch edits a private copy on the first write.
struct CreationState {
    Actor actor;
    Inventory inventory;
    std::optional<unsigned> originalAppearance;
    std::string soundSet;
    int package{}; // CCCreature default, overridden by the initial UTC
    int tacticPreset{};
    std::vector<int> presetIds;
    using Quickslot = ActorQuickslot;
    Quickslots quickslots;

    CreationState(Actor hero, Inventory items);
    ItemHolder &holder() { return inventory.holders.at(actor.id); }
    void bind(AreaContext &context) const;
    // Apply only changes owned by this state. Plot, property and other
    // host changes use the same staged commit as any module dispatch.
    void apply(const AreaEffects &effects);
    void equipment(Inventory source, bool replaceBag);
    void destroyItem(unsigned id);
    unsigned addItem(InventoryItem item);
    void setAbility(const Worksheets &tables, int id, bool add);
    void clearAbilities(const Worksheets &tables, int type);
    int nextFreeQuickslot(int first) const;
    void setQuickslot(const Worksheets &tables, int slot, int ability, std::string tag);
    void tacticCount(unsigned size);
    void tacticEntry(const Worksheets &tables, unsigned index, const TacticEntry &entry);
    bool resetPreset(int id);
};

int countAbilities(const Worksheets &tables, const Actor &actor, int type, int guiType);
void changeAbility(const Worksheets &, Actor &, int id, bool add);
void clearAbilityList(const Worksheets &, Actor &, int type, Quickslots *slots = nullptr);
void assignQuickslot(Quickslots &, const Worksheets &, const Inventory &, unsigned actor,
                     int slot, int ability, std::string tag);
bool abilityAvailable(const Worksheets &tables, const Actor &actor, int ability,
                      const std::function<float(int,int)> &property);
} // namespace dao::vita::campaign
