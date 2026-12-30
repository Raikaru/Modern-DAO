#include "character.h"
#include "area.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"

#include <algorithm>

namespace dao::vita::campaign {
namespace {
int kind(const Worksheets &rules, int id)
{
    return int(rules.number(1,id,0xe1a8f4ea).value_or(0));
}
bool has(const Actor &actor,int id)
{
    return std::find(actor.abilities.begin(),actor.abilities.end(),id) != actor.abilities.end();
}
void require(bool ok)
{
    if (!ok) throw std::runtime_error("Invalid character creation state");
}
} // namespace

CreationState::CreationState(Actor hero, Inventory items)
    : actor(std::move(hero)), inventory(std::move(items)), originalAppearance(actor.appearance)
{
    inventory.validate();
    require(actor.id != ~0u && holder().type == ScriptConst::OBJECT_TYPE_CREATURE &&
            holder().shared == inventory.party);
    // CCCreature, CreatureAbilities and PartyTactics constructor defaults.
    if (!actor.activeModals) actor.activeModals.emplace();
    if (!actor.canLevelUp) actor.canLevelUp = false;
    if (!actor.autoLevel) actor.autoLevel = 0;
    actor.active = true;
    if (!holder().tactics) holder().tactics = SavedTactics::initial();
}

void CreationState::bind(AreaContext &context) const
{
    context.creation = this;
    context.inventory = &inventory;
    context.savedActor = [this](unsigned id) -> const Actor * { return id == actor.id ? &actor : nullptr; };
    context.hasAbility = [this](unsigned id,int ability) { return id == actor.id && has(actor,ability); };
    context.modalActive = [this](unsigned id,int ability) {
        const auto &list = *actor.activeModals;
        return id == actor.id && std::find(list.begin(),list.end(),ability) != list.end();
    };
    context.immortal = [this](unsigned id) {
        return id == actor.id ? actor.immortal : std::nullopt;
    };
    context.appearance = [this](unsigned id) {
        if (id != actor.id || !actor.appearance) throw UnsupportedScript("Missing creation appearance");
        return *actor.appearance;
    };
}

void CreationState::apply(const AreaEffects &effects)
{
    auto next = effects.creation ? *effects.creation : *this;
    require(next.actor.id == actor.id && next.inventory.module == inventory.module &&
            next.inventory.party == inventory.party && next.inventory.area == inventory.area);
    next.inventory.apply(effects.indestructible,effects.capacities,effects.inventoryChanges);
    for (const auto &change : effects.levelChanges) if (change.actor == actor.id) {
        next.actor.autoLevel = change.state.autoLevel;
        next.actor.canLevelUp = change.state.canLevelUp;
    }
    next.inventory.validate();
    *this = std::move(next);
}

void CreationState::equipment(Inventory source, bool replaceBag)
{
    source.validate();
    require(source.party == inventory.party && source.module == inventory.module &&
            source.area == inventory.area && source.holders.at(actor.id).shared == source.party);
    auto &target = holder();
    auto &gear = source.holders.at(actor.id);
    for (auto worn : target.equipped) inventory.items.erase(worn.id);
    target.equipped = std::move(gear.equipped);
    auto transfer = [&](unsigned id) {
        require(inventory.items.emplace(id,std::move(source.items.at(id))).second);
    };
    for (auto worn : target.equipped) transfer(worn.id);
    if (replaceBag) {
        auto &to = inventory.holders.at(inventory.party);
        auto &from = source.holders.at(source.party);
        auto move = [&](auto &dst,auto &src) {
            for (auto id : dst) inventory.items.erase(id);
            dst = std::move(src);
            for (auto id : dst) transfer(id);
        };
        move(to.backpack,from.backpack);
        move(to.plot,from.plot);
    }
    inventory.validate();
}

void CreationState::destroyItem(unsigned id)
{
    if (!inventory.items.count(id)) return;
    auto &gear = holder().equipped;
    auto &party = inventory.holders.at(inventory.party);
    gear.erase(std::remove_if(gear.begin(),gear.end(),[id](auto &slot) { return slot.id == id; }),gear.end());
    for (auto list : {&party.backpack,&party.plot})
        list->erase(std::remove(list->begin(),list->end(),id),list->end());
    inventory.items.erase(id);
    inventory.validate();
}

unsigned CreationState::addItem(InventoryItem item)
{
    auto &party = inventory.holders.at(inventory.party);
    const unsigned id = item.id;
    auto &bag = item.plot ? party.plot : party.backpack;
    require(inventory.items.emplace(id,std::move(item)).second);
    bag.push_back(id);
    inventory.validate();
    return id;
}

int countAbilities(const Worksheets &tables,const Actor &actor,int type,int guiType)
{
    // CountAbilities uses all four lists for zero. GetAbilityVector
    // redirects an invalid nonzero list selector to the talents list.
    if (type < 0 || type > 4) type = 1;
    int count = 0;
    for (int id : actor.abilities) {
        if (type && kind(tables,id) != type) continue;
        if (guiType && tables.number(1,id,0xde32796d) != unsigned(guiType)) continue;
        ++count;
    }
    return count;
}

bool abilityAvailable(const Worksheets &tables,const Actor &actor,int id,
                      const std::function<float(int,int)> &property)
{
    const auto type = kind(tables,id);
    if (!type) return false;
    auto number = [&](unsigned column) { return int(tables.number(1,id,column).value_or(0)); };
    const auto level = number(0xe17ef364), prior = number(0x04d6c80a), attr = number(0xb15c2b51);
    if (int(property(ScriptConst::PROPERTY_SIMPLE_LEVEL,ScriptConst::PROPERTY_VALUE_TOTAL)) < level ||
        (prior && !has(actor,prior)) ||
        (attr && property(attr,ScriptConst::PROPERTY_VALUE_BASE) < number(0x7cfe85d1))) return false;
    const auto gui = number(0xde32796d);
    if (type != 1 || !tables.number(0x6f,gui,0x9c01305e).value_or(0)) return true;
    // Hidden group gates in AbilityChains do not increase rank.
    int rank = 1;
    for (int parent = prior, depth = 0; parent && kind(tables,parent) == type; ++depth) {
        require(depth < 32);
        if (tables.number(1,parent,0xde32796d) != 12u) ++rank;
        parent = int(tables.number(1,parent,0x04d6c80a).value_or(0));
    }
    // Same four Combat Training abilities checked by IsAbilityAvailable.
    for (int i = 0; i < 4; ++i) if (has(actor,0x18707-i)) return rank <= 4-i;
    return false;
}

void CreationState::setAbility(const Worksheets &tables,int id,bool add)
{
    changeAbility(tables,actor,id,add);
}

void changeAbility(const Worksheets &tables,Actor &actor,int id,bool add)
{
    const int type = kind(tables,id);
    if (id <= 0 || type <= 0 || type >= 4) return;
    auto &list = actor.abilities;
    auto it = std::find(list.begin(),list.end(),id);
    if (add) {
        if (it == list.end()) list.push_back(id);
    } else if (it != list.end()) list.erase(it);
}
void CreationState::clearAbilities(const Worksheets &tables,int type)
{
    clearAbilityList(tables,actor,type,&quickslots);
}

void clearAbilityList(const Worksheets &tables,Actor &actor,int type,Quickslots *slots)
{
    // Type four belongs to equipment and survives character resets.
    auto &list = actor.abilities;
    list.erase(std::remove_if(list.begin(),list.end(),[&](int id) {
        auto k = kind(tables,id);
        if (k < 1 || k >= 4 || (type && k != type)) return false;
        // A reset removes the corresponding quickslots. REMOVEABILITY
        // preserves them so reactivation restores the same bindings.
        if (slots) for (auto it = slots->begin(); it != slots->end();) {
            if (it->second.ability == id) it = slots->erase(it);
            else ++it;
        }
        return true;
    }),list.end());
}

static int nextFree(const Quickslots &quickslots,int first)
{
    // The game's initial last index is zero even when the map is empty.
    if (quickslots.empty()) return std::max(1,first);
    while (first < 50 && quickslots.count(first)) ++first;
    return first;
}

int CreationState::nextFreeQuickslot(int first) const
{
    return nextFree(quickslots,first);
}

void CreationState::setQuickslot(const Worksheets &tables,int slot,int ability,std::string tag)
{
    assignQuickslot(quickslots,tables,inventory,actor.id,slot,ability,std::move(tag));
}

void assignQuickslot(Quickslots &quickslots,const Worksheets &tables,const Inventory &inventory,
                     unsigned actor,int slot,int ability,std::string tag)
{
    if (!ability) {
        quickslots.erase(slot);
        return;
    }
    std::string resource;
    if (!tag.empty()) {
        for (auto id : inventory.list(actor,1,0,tag,false)) {
            const auto &item = inventory.items.at(id);
            if (item.ability == ability) { resource = item.resource; break; }
        }
        if (resource.empty()) return;
    }
    if (tables.number(1,ability,0xacefc4c2) == 3u) return;
    if (slot == -1) {
        for (const auto &entry : quickslots)
            if (entry.second.ability == ability && entry.second.tag == tag) return;
        slot = nextFree(quickslots,kind(tables,ability) == 3 ? 9 : 0);
    }
    if (slot >= 0 && slot < 50) quickslots[slot] = {ability,std::move(tag),std::move(resource)};
}

void CreationState::tacticCount(unsigned count)
{
    holder().tactics->resize(count);
}

SavedTactics SavedTactics::initial()
{
    SavedTactics result;
    result.enabled = true;
    result.preset = 0;
    result.resize(4);
    return result;
}

void SavedTactics::resize(unsigned count)
{
    if (count > 1024) throw UnsupportedScript("Tactics count limit");
    TacticEntry blank;
    blank.enabled = true;
    blank.targetObject = blank.conditionObject = 0;
    entries.resize(count,blank);
}

bool CreationState::resetPreset(int id)
{
    auto &table = *holder().tactics;
    table.presetIds = presetIds;
    return table.resetPreset(id);
}

bool SavedTactics::resetPreset(int id)
{
    if (std::find(presetIds.begin(),presetIds.end(),id) == presetIds.end()) return false;
    for (auto &row : entries) {
        row.enabled = true;
        row.target = row.condition = row.command = row.parameter = 0;
        row.itemTag.clear();
    }
    return true;
}

void CreationState::tacticEntry(const Worksheets &tables,unsigned index,const TacticEntry &entry)
{
    holder().tactics->setEntry(tables,actor,inventory,index,entry);
}

void SavedTactics::setEntry(const Worksheets &tables,const Actor &actor,const Inventory &inventory,
                            unsigned index,const TacticEntry &entry)
{
    if (index >= entries.size()) return;
    auto number = [&](int table,int row,unsigned column) {
        return tables.number(table,row,column).value_or(0);
    };
    // SETTACTICENTRY requires all four follower AI flags. The original
    // passes the group flag, rather than the group ID, to IsCommandValid.
    constexpr unsigned follower = 0x2a1af533, useType = 0xacefc4c2, visible = 0x50a30845;
    const auto group = number(0x89,entry.condition,0x56bb2ec7);
    const auto flag = number(0x8b,int(group),follower);
    if (!number(0x89,entry.condition,follower) || !flag || !number(0x8c,entry.target,follower) ||
        !number(0x8d,entry.command,follower)) return;
    const auto target = number(0x8c,entry.target,0x12a02374);
    const auto use = tables.number(0x8d,entry.command,useType);
    const auto item = tables.number(0x8d,entry.command,0x58d1de43);
    const auto abilityTarget = 0x0f642429u;
    auto available = [&](int type,bool specific) {
        const bool aoe = number(0x8b,int(flag),0x8a2e61df) != 0;
        for (int id : actor.abilities) {
            if ((specific && id != entry.parameter) || kind(tables,id) == 4 ||
                number(1,id,useType) != unsigned(type) || !number(1,id,visible)) continue;
            if (type == 2) return true;
            // ListAbilities tests the target bit against the union of
            // all three bits. It still requires a readable target field.
            auto area = tables.number(1,id,0x2eb7565c);
            if (tables.number(1,id,abilityTarget) && area && (!aoe || *area)) return true;
        }
        return false;
    };
    bool valid = false;
    if (use && item && (target & number(0x8d,entry.command,0x77485db5))) {
        if (*use == 0) valid = true;
        if (*use == 2) valid = available(2,false);
        if (*use == 4 && !*item) valid = available(4,false);
        if (*use == 4 && *item) {
            unsigned bit = entry.target == 1 ? 1 : entry.target == 3 ? 4 : 2;
            for (auto id : inventory.holders.at(inventory.party).backpack) {
                const int ability = inventory.items.at(id).ability;
                if (ability && number(1,ability,visible) && (number(1,ability,abilityTarget) & bit)) {
                    valid = true;
                    break;
                }
            }
        }
    }
    if (!valid && !(entry.command == 4 && available(4,true))) return;
    auto &row = entries[index];
    row.enabled = entry.enabled;
    row.target = entry.target;
    row.condition = entry.condition;
    row.command = entry.command;
    row.parameter = entry.parameter;
}
} // namespace dao::vita::campaign
