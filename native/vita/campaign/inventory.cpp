#include "inventory.h"
#include "catalog.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"
#include <cmath>
#include <cstring>
#include <set>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
using namespace ScriptConst;
void ensure(bool valid)
{
    if (!valid) throw std::runtime_error("Invalid inventory ownership");
}

template<class F>
void possessions(const Inventory &state, unsigned owner, F visit)
{
    const auto row = state.holders.find(owner);
    if (row == state.holders.end()) return;
    const auto &actor = row->second;
    const auto &bag = actor.shared == ~0u ? actor : state.holders.at(actor.shared);
    // CCCreature::FindItemByTag searches inventory before personal gear.
    for (auto id : bag.backpack) if (!visit(state.items.at(id))) return;
    for (auto id : bag.plot) if (!visit(state.items.at(id))) return;
    for (const auto &entry : actor.equipped) if (!visit(state.items.at(entry.id))) return;
}
} // namespace

float InventoryItem::stat(const Worksheets &rules, int statId) const
{
    // CCItem::GetStat picks the column by name, then applies the item's
    // material multiplier only when the material row and factor are valid.
    const auto column = worksheetHash(rules.text(0x6d,statId,0xb49ca166));
    auto read = [&](int table, int row, float fallback) {
        auto bits = rules.number(table,row,column);
        if (!bits) return fallback;
        float value;
        std::memcpy(&value,&*bits,sizeof(value));
        if (!std::isfinite(value)) throw std::runtime_error("Invalid item statistic");
        return value;
    };
    const float value = read(0x6e,base,0.f);
    const int row = int(rules.number(0x59,material,0x56bce3d9).value_or(0));
    const float multiplier = row ? read(0x9f,row,1.f) : 1.f;
    return value * (multiplier > 0.f ? multiplier : 1.f);
}

const InventoryItem *Inventory::find(unsigned id) const
{
    auto it = items.find(id);
    return it == items.end() ? nullptr : &it->second;
}

std::vector<unsigned> Inventory::list(unsigned owner, int mode, int base, std::string_view tag,
                                      bool backpackOnly) const
{
    std::vector<unsigned> result;
    const auto row = holders.find(owner);
    if (row == holders.end()) return result;
    const auto &actor = row->second;
    const bool creature = actor.type == OBJECT_TYPE_CREATURE;
    // GETITEMSININVENTORY handles creatures, placeables and stores only.
    // For the latter two it ignores the equipment and base type filters.
    if (!creature && actor.type != OBJECT_TYPE_PLACEABLE && actor.type != OBJECT_TYPE_STORE) return result;
    const auto &bag = actor.shared == ~0u ? actor : holders.at(actor.shared);
    auto accept = [&](unsigned id) {
        const auto &item = items.at(id);
        if (creature && base && item.base != base) return;
        if (!tag.empty() && tag != item.tag) return;
        result.push_back(id);
    };
    if (creature && mode > 0)
        for (const auto &entry : actor.equipped) accept(entry.id);
    if (!creature || mode != 2) {
        for (auto id : bag.backpack) accept(id);
        if (!creature || !backpackOnly) for (auto id : bag.plot) accept(id);
    }
    return result;
}

unsigned Inventory::first(unsigned owner, std::string_view tag) const
{
    unsigned result = ~0u;
    possessions(*this,owner,[&](const auto &item) {
        if (item.tag != tag) return true;
        result = item.id;
        return false;
    });
    return result;
}

int Inventory::count(unsigned owner, std::string_view tag) const
{
    unsigned result = 0;
    possessions(*this,owner,[&](const auto &item) {
        if (item.tag == tag) result += unsigned(item.quantity());
        return true;
    });
    return int(result);
}

unsigned Inventory::equipped(unsigned owner, unsigned slot, unsigned set) const
{
    const auto row = holders.find(owner);
    if (row == holders.end() || row->second.type != OBJECT_TYPE_CREATURE) return ~0u;
    const auto &actor = row->second;
    auto get = [&](unsigned key, unsigned weaponSet) {
        for (const auto &entry : actor.equipped)
            if (entry.slot == key && entry.set == weaponSet) return entry.id;
        return ~0u;
    };
    // GETITEMINEQUIPSLOT checks a creature's bite before the requested
    // main-hand slot, using the current set for that first lookup.
    if (slot == INVENTORY_SLOT_MAIN)
        if (const auto bite = get(INVENTORY_SLOT_BITE,actor.activeSet); bite != ~0u) return bite;
    return get(slot, set >= 2 ? actor.activeSet : set);
}

void Inventory::validate() const
{
    ensure(module != ~0u && area != ~0u && party != ~0u && module != area &&
           module != party && area != party);
    ensure(holders.count(party) && holders.at(party).type == OBJECT_TYPE_PARTY);
    std::set<unsigned> used;
    auto consume = [&](unsigned id) {
        ensure(id != ~0u && id != module && id != area && !holders.count(id));
        ensure(used.insert(id).second && items.count(id) && items.at(id).id == id);
    };
    for (const auto &[owner,row] : holders) {
        ensure(owner != ~0u && owner != module && owner != area);
        const bool creature = row.type == OBJECT_TYPE_CREATURE;
        ensure(creature || row.type == OBJECT_TYPE_PLACEABLE || row.type == OBJECT_TYPE_STORE ||
               (owner == party && row.type == OBJECT_TYPE_PARTY));
        ensure(row.shared == ~0u || (creature && row.shared == party &&
               row.backpack.empty() && row.plot.empty()));
        ensure(row.activeSet < 2 && (creature || row.equipped.empty()));
        ensure(creature || (!row.eventScript && row.disabledEvents.empty() && !row.orientation &&
                            !row.combatantType && !row.rank && !row.classRanks && !row.orders &&
                            !row.plotObject && !row.packageAI && !row.gore && !row.tactics &&
                            !row.templateWeaponsDrawn &&
                            row.nameId == ~0u && row.nameOverride.empty()));
        ensure(!row.gore || (*row.gore >= 0 && *row.gore <= 1));
        if (row.tactics) {
            ensure(row.tactics->entries.size() <= 1024);
            for (const auto &entry : row.tactics->entries)
                ensure(unsigned(entry.target) <= 255 && unsigned(entry.condition) <= 65535 &&
                       entry.itemTag.size() <= 128 && entry.itemTag.find('\0') == std::string::npos);
        }
        ensure(!row.classRanks || row.classRanks->size() <= 1024);
        ensure(!row.orders || row.orders->pending.size() <= 1024);
        ensure(!row.orders || !row.orders->subactions || row.orders->subactions->size() <= 1024);
        ensure(row.disabledEvents.size() <= 4096);
        std::set<std::pair<unsigned,unsigned>> slots;
        for (const auto &entry : row.equipped) {
            ensure(entry.slot < INVENTORY_SLOT_INVALID && entry.set < 2 &&
                   slots.emplace(entry.slot,entry.set).second);
            consume(entry.id);
        }
        for (auto id : row.backpack) consume(id);
        for (auto id : row.plot) consume(id);
    }
    ensure(used.size() == items.size());
}

void Inventory::validateParty(const Snapshot &group) const
{
    ensure(group.moduleId == module && group.areaId == area && group.partyId == party);
    for (const auto &[id,owner] : holders) {
        if (owner.shared != ~0u) ensure(group.findActor(id));
        else ensure(!group.findActor(id));
    }
    for (const auto &[id,item] : items) ensure(!group.findActor(id));
    for (const auto *members : {&group.party, &group.reserve})
        for (const auto &actor : *members)
            ensure(holders.count(actor.id) && holders.at(actor.id).shared == party);
}

void Inventory::validateChanges(const std::vector<std::pair<unsigned,bool>> &changes,
                                const std::vector<std::pair<unsigned,int>> &capacities) const
{
    for (const auto &entry : changes) ensure(items.count(entry.first));
    for (auto [id,value] : capacities)
        ensure(holders.count(id) && holders.at(id).shared == ~0u && value >= 1 && value <= 125);
}

void Inventory::apply(const std::vector<std::pair<unsigned,bool>> &changes,
                      const std::vector<std::pair<unsigned,int>> &capacities)
{
    validateChanges(changes,capacities);
    for (auto [id,flag] : changes) items.at(id).indestructible = flag;
    for (auto [id,value] : capacities) holders.at(id).capacity = value;
}
} // namespace dao::vita::campaign
