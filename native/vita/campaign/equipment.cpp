#include "inventory.h"
#include "area.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace dao::vita::campaign {
namespace {
using namespace ScriptConst;

const Worksheets &tables(const AreaContext &context)
{
    if (!context.worksheets) throw UnsupportedScript("Missing equipment worksheets");
    return *context.worksheets;
}

} // namespace

void InventoryItem::applyStats(const AreaContext &context,AreaEffects &effects,unsigned owner,float sign) const
{
    const auto &rules = tables(context);
    if (!rules.contains(0x6d) || !rules.contains(0x6e) ||
        !rules.contains(0x59) || !rules.contains(0x9f)) return;
    for (int row : rules.rowIds(0x6d)) {
        const int property = int(rules.number(0x6d,row,0xd6505aa1).value_or(0));
        if (!property) continue;
        const float value = stat(rules,row);
        if (!value) continue;
        if (!context.statistics) throw UnsupportedScript("Missing equipment property state");
        context.statistics->write(context,effects.propertyChanges,owner,property,
                                  PROPERTY_VALUE_MODIFIER,sign * value,true);
    }
}

namespace {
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

bool canUseConditionedAbility(const AreaContext &context,unsigned actor,int ability,
                              int mask,const AreaEffects *staged,int *reason)
{
    const auto &rules = tables(context);
    const auto flags = rules.number(1,ability,0xb1caee1d).value_or(0) & unsigned(mask);
    auto require = [&](bool valid,int message) {
        if (!valid && reason) *reason = message;
        return valid;
    };
    if (flags & 0xc7) {
        const auto *inventory = context.inventoryOf(actor);
        if (!inventory) throw UnsupportedScript("Missing ability equipment");
        const InventoryChanges *pending = nullptr;
        if (staged) pending = inventory == context.templateInventory
            ? &staged->templateInventoryChanges : &staged->inventoryChanges;
        const auto &holder = inventory->holders.at(actor);
        const auto &worn = pending ? pending->worn(actor,holder) : holder.equipped;
        unsigned main = 0, other = 0, mainSlots = 0;
        // ForScript_CanUseConditionedAbility examines actual active
        // hand slots. The script bite substitution does not apply.
        for (const auto &entry : worn) {
            if (entry.set != holder.activeSet ||
                (entry.slot != INVENTORY_SLOT_MAIN && entry.slot != INVENTORY_SLOT_OFFHAND)) continue;
            const auto *item = inventory->find(entry.id,pending);
            if (!item) throw UnsupportedScript("Missing ability hand item");
            const auto type = rules.number(6,item->base,0x12a02374).value_or(0);
            if (entry.slot == INVENTORY_SLOT_MAIN) {
                main = type;
                mainSlots = rules.number(6,item->base,0xd5b0ae22).value_or(0);
            } else other = type;
        }
        // Later style checks overwrite earlier checks. A ranged weapon
        // requirement is the only mutually exclusive branch.
        bool valid = true;
        if (flags & 4) valid = require(main == 6,0x364d9);
        else {
            if (flags & 1) valid = require(main == 2 || other == 2 || !main,0x364da);
            if (flags & 2) valid = require(other == 3,0x364db);
            if (flags & 0x40) valid = require(main == 2 && other == 2,0x4d082);
            if (flags & 0x80)
                valid = require(main == 2 && mainSlots == (1u << INVENTORY_SLOT_MAIN),0x5c674);
        }
        if (!valid) return false;
    }
    if (flags & 0x100) {
        std::optional<unsigned> appearance;
        if (context.appearance) appearance = context.appearance(actor);
        else if (const auto *data = context.actorData(actor)) appearance = data->appearance;
        if (!appearance) throw UnsupportedScript("Missing ability appearance");
        const auto group = rules.number(2,int(*appearance),0x9274062d).value_or(0);
        if (!require((rules.number(1,ability,0xc7e5bb24).value_or(0) & group) != 0,0x5d8be))
            return false;
    }
    if (flags & 0xe00) {
        float value;
        if (context.statistics) {
            const std::vector<PropertyChange> none;
            value = context.statistics->get(context,staged ? staged->propertyChanges : none,
                                            actor,0x1b,PROPERTY_VALUE_BASE);
        } else if (context.property) value = context.property(actor,0x1b,PROPERTY_VALUE_BASE);
        else throw UnsupportedScript("Missing ability class");
        if (!std::isfinite(value)) throw std::runtime_error("Invalid ability class");
        const auto cls = std::trunc(value);
        if (cls == 1 && !require(flags & 0x800,0x5d8bf)) return false;
        if (cls == 2 && !require(flags & 0x200,0x5d8c0)) return false;
        if (cls == 3 && !require(flags & 0x400,0x5d8c1)) return false;
    }
    if (flags & 0x10) {
        const int modal = int(rules.number(1,ability,0x07342ea2).value_or(0));
        if (modal) {
            const std::vector<int> *active = nullptr;
            if (staged) {
                const auto it = staged->actorUpdates.find(actor);
                if (it != staged->actorUpdates.end() && it->second.activeModals)
                    active = &*it->second.activeModals;
            }
            if (!active && context.modalActive) return require(context.modalActive(actor,modal),0x4be85);
            if (!active) {
                const auto *data = context.actorData(actor);
                if (!data || !data->activeModals) throw UnsupportedScript("Missing active modal list");
                active = &*data->activeModals;
            }
            return require(std::find(active->begin(),active->end(),modal) != active->end(),0x4be85);
        }
    }
    return true;
}

std::optional<WornItem> Inventory::equip(unsigned owner, unsigned id, int slot, int set,
                                         const AreaContext &context, AreaEffects &effects,
                                         InventoryChanges &pending,
                                         std::vector<EquipmentEffect> &modifiers) const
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
    for (const auto &[property,power] : item->grouping->properties) {
        auto cell = [&rules,property=property](unsigned column) {
            return rules.number(0x6b,property,column).value_or(0);
        };
        const auto type = cell(0x4fe5e973);
        if (type == 3) throw UnsupportedScript("Equipment requires use test");
        if (weaponSet != holder.activeSet) continue;
        if ((type == 1 || type == 2) && cell(0x9512145e))
            throw UnsupportedScript("Equipment requires visual effect dispatch");
        // CCItem::ApplyProperty uses the effect column only for type 1.
        // Its power multiplier names one float column, not both.
        if (type != 1) continue;
        const auto effect = int(cell(0x3ba07a8a));
        if (!effect) continue;
        const auto scaled = worksheetHash(rules.text(0x6b,property,0x36001b03));
        auto parameter = [&,power=power](unsigned column) {
            const auto raw = cell(column);
            float value;
            std::memcpy(&value,&raw,sizeof(value));
            if (scaled == column) value *= float(power);
            if (!std::isfinite(value)) throw std::runtime_error("Invalid equipment effect parameter");
            return value;
        };
        modifiers.push_back({effect,{int(cell(0xa3630beb)),int(cell(0xba783aaa))},
                                     {parameter(0x861984a9),parameter(0x9f02b5e8)}});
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
    if (weaponSet == holder.activeSet) item->applyStats(context,effects,owner,1.f);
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
        item->applyStats(context,effects,owner,-1.f);
        auto &changed = pending.edit(*item).next;
        changed.material = material;
        changed.price->current = cost;
        changed.applyStats(context,effects,owner,1.f);
    }
}
} // namespace dao::vita::campaign
