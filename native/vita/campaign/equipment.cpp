#include "inventory.h"
#include "area.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"

#include <algorithm>

namespace dao::vita::campaign {
namespace {
using namespace ScriptConst;

const Worksheets &tables(const AreaContext &context)
{
    if (!context.worksheets) throw UnsupportedScript("Missing equipment worksheets");
    return *context.worksheets;
}

void applyStats(const AreaContext &context, AreaEffects &effects, unsigned owner,
                const InventoryItem &item, float sign)
{
    const auto &rules = tables(context);
    if (!rules.contains(0x6d) || !rules.contains(0x6e) ||
        !rules.contains(0x59) || !rules.contains(0x9f)) return;
    for (int row : rules.rowIds(0x6d)) {
        const int property = int(rules.number(0x6d,row,0xd6505aa1).value_or(0));
        if (!property) continue;
        const float value = item.stat(rules,row);
        if (!value) continue;
        if (!context.statistics) throw UnsupportedScript("Missing equipment property state");
        context.statistics->write(context,effects.propertyChanges,owner,property,
                                  PROPERTY_VALUE_MODIFIER,sign * value,true);
    }
}

unsigned slotMask(const AreaContext &context, unsigned owner)
{
    const auto &rules = tables(context);
    unsigned result = ~0u;
    // LoadEquipmentLayout uses the first row as the default, then tag
    // matches in table order. The constructor enables all slots.
    const auto *actor = context.actorData(owner);
    if (!actor || !rules.contains(0xa1)) return result;
    const auto &rows = rules.rowIds(0xa1);
    for (int row : rows)
        if (row == rows.front() || rules.text(0xa1,row,0x88578372) == actor->tag)
            result = rules.number(0xa1,row,0xbf749e61).value_or(result);
    return result;
}
} // namespace

std::optional<WornItem> Inventory::equip(unsigned owner, unsigned id, int slot, int set,
                                         const AreaContext &context, AreaEffects &effects,
                                         InventoryChanges &pending) const
{
    const auto *item = find(id,&pending);
    auto row = holders.find(owner);
    if (!item || item->damaged || row == holders.end() || row->second.type != OBJECT_TYPE_CREATURE)
        return {};
    const auto &holder = row->second;
    const auto &rules = tables(context);
    const unsigned mask = rules.number(6,item->base,0xd5b0ae22).value_or(0);
    if (!(mask & slotMask(context,owner))) return {};
    const auto weaponSet = unsigned(set) < 2 ? unsigned(set) : holder.activeSet;
    const auto &gear = pending.worn(owner,holder);
    auto canEquip = [&](unsigned destination) {
        if (destination >= 20 || !(mask & (1u << destination))) return false;
        for (auto worn : gear) if (worn.set == weaponSet && worn.slot == destination) {
            const auto *existing = find(worn.id,&pending);
            if (!existing || !existing->grouping) throw UnsupportedScript("Missing equipment flags");
            if (existing->grouping->irremovable) return false;
        }
        return true;
    };
    if (slot == INVENTORY_SLOT_INVALID) {
        slot = 0;
        while (slot < 20 && !canEquip(unsigned(slot))) ++slot;
    }
    if (!canEquip(unsigned(slot))) return {};
    // Moving to an occupied slot, ammunition generation, and hand swaps
    // require additional displacement and property-effect callbacks.
    for (auto worn : gear)
        if (worn.set == weaponSet && worn.slot == unsigned(slot))
            throw UnsupportedScript("Equipment replacement requires displacement");
    if (slot <= INVENTORY_SLOT_RANGEDAMMO || rules.number(6,item->base,0xe6203b7e).value_or(0))
        throw UnsupportedScript("Hand equipment requires weapon set refresh");
    if (!item->grouping) throw UnsupportedScript("Missing equipment properties");
    for (const auto &entry : item->grouping->properties) {
        // CCItem::ApplyProperty selects a handler by apply type. A
        // visual-only property with no visual row has nothing to apply.
        const auto id = entry.first;
        const auto type = rules.number(0x6b,id,0x4fe5e973).value_or(0);
        if (type == 3) throw UnsupportedScript("Equipment requires use test");
        if (type == 1 && rules.number(0x6b,id,0x3ba07a8a).value_or(0))
            throw UnsupportedScript("Equipment requires item effect dispatch");
        if ((type == 1 || type == 2) && rules.number(0x6b,id,0x9512145e).value_or(0))
            throw UnsupportedScript("Equipment requires visual effect dispatch");
    }
    const auto bagId = holder.shared == ~0u ? owner : holder.shared;
    const auto &bag = holders.at(bagId);
    const auto &items = pending.contents(bagId,item->plot,bag);
    const auto it = std::find(items.begin(),items.end(),id);
    if (it == items.end()) throw UnsupportedScript("Equipment transfer between owners");
    const auto index = it - items.begin();
    auto &list = pending.editBag(bagId,item->plot,item->plot ? bag.plot : bag.backpack);
    list.erase(list.begin()+index);
    auto &next = pending.editEquipment(owner,holder).next;
    const WornItem destination{id,unsigned(slot),weaponSet};
    auto where = std::find_if(next.begin(),next.end(),[&](WornItem value) {
        if (value.set == weaponSet) return value.slot > unsigned(slot);
        return weaponSet == holder.activeSet;
    });
    next.insert(where,destination);
    if (weaponSet == holder.activeSet) applyStats(context,effects,owner,*item,1.f);
    return destination;
}

void Inventory::scaleEquipment(unsigned owner, int level, unsigned areaRow, const AreaContext &context,
                               AreaEffects &effects, InventoryChanges &pending) const
{
    const auto &holder = holders.at(owner);
    if (!holder.combatantType) throw UnsupportedScript("Missing equipment combatant type");
    if (*holder.combatantType != CREATURE_TYPE_COMBATANT) return;
    auto &gear = pending.editEquipment(owner,holder);
    if (!level && gear.scaled) return;
    gear.scaled = true;
    if (level <= 0 && !areaRow) return;
    const auto &rules = tables(context);
    if (level <= 0) level = int(rules.number(0xe1,int(areaRow),0x39e0446f).value_or(~0u));
    // ForScript_ScaleEquippedItems addresses the eight material columns
    // by the level divided by three. It does not clamp out-of-range tiers.
    static constexpr unsigned columns[] = {
        0xee7d8e65,0xc550dda6,0xdc4bece7,0x930a7a20,0x8a114b61,0xa13c18a2,0xb82729e3,0x3fbf352c
    };
    const auto tier = unsigned(level / 3);
    if (tier >= std::size(columns)) return;
    for (const auto &worn : gear.next) {
        if (worn.set != holder.activeSet || worn.slot > INVENTORY_SLOT_BITE ||
            worn.slot == 3 || worn.slot == INVENTORY_SLOT_CLOAK) continue;
        const auto *item = find(worn.id,&pending);
        if (!item) throw UnsupportedScript("Missing equipped item");
        if (!rules.number(6,item->base,0x66f63962).value_or(0)) continue;
        if (!item->traits) throw UnsupportedScript("Missing equipment material progression");
        const auto progression = item->traits->materialProgression;
        if (!progression) continue;
        const int material = int(rules.number(0xc7,progression,columns[tier]).value_or(0));
        if (!material || material == item->material) continue;
        if (item->traits->hasRunes.value_or(true))
            throw UnsupportedScript("Equipment scaling requires rune updates");
        const auto cost = item->calculateCost(rules,material);
        applyStats(context,effects,owner,*item,-1.f);
        auto &changed = pending.edit(*item).next;
        changed.material = material;
        changed.price->current = cost;
        applyStats(context,effects,owner,changed,1.f);
    }
}
} // namespace dao::vita::campaign
