#include "inventory.h"
#include "area.h"
#include "catalog.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <set>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
using namespace ScriptConst;
void ensure(bool valid)
{
    if (!valid) throw std::runtime_error("Invalid inventory ownership");
}

bool sameGroup(const InventoryItem &item,int material,const InventoryItem &other,
               const std::vector<std::pair<unsigned,bool>> &flags)
{
    auto indestructible = [&](const InventoryItem &entry) {
        for (auto it=flags.rbegin(); it!=flags.rend(); ++it)
            if (it->first == entry.id) return it->second;
        return entry.indestructible;
    };
    if (item.tag != other.tag || material != other.material || item.ability != other.ability ||
        item.damaged != other.damaged || indestructible(item) != indestructible(other)) return false;
    if (!item.grouping || !other.grouping) throw UnsupportedScript("Missing item grouping");
    return item.grouping->irremovable == other.grouping->irremovable &&
           item.grouping->properties == other.grouping->properties;
}

template<class F>
void possessions(const Inventory &state, unsigned owner, const InventoryChanges *pending, F visit)
{
    const auto row = state.holders.find(owner);
    if (row == state.holders.end()) return;
    const auto &actor = row->second;
    const auto id = actor.shared == ~0u ? owner : actor.shared;
    const auto &bag = state.holders.at(id);
    auto inspect = [&](unsigned key) {
        const auto *item = state.find(key,pending);
        ensure(item != nullptr);
        return visit(*item);
    };
    // CCCreature::FindItemByTag searches inventory before personal gear.
    for (auto key : pending ? pending->contents(id,false,bag) : bag.backpack)
        if (!inspect(key)) return;
    for (auto key : pending ? pending->contents(id,true,bag) : bag.plot)
        if (!inspect(key)) return;
    for (const auto &entry : pending ? pending->worn(owner,actor) : actor.equipped)
        if (!inspect(entry.id)) return;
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

int InventoryItem::calculateCost(const Worksheets &rules, int materialType) const
{
    if (!price || !grouping || !traits || !traits->hasRunes || *traits->hasRunes)
        throw UnsupportedScript("Missing plain item price inputs");
    // CCItem::RecalculateCost truncates the scaled base before adding
    // each property's power times its integer price multiplier.
    const int row = int(rules.number(0x59,materialType,0x56bce3d9).value_or(1));
    float scale = 1;
    if (const auto raw = rules.number(0x9f,row,0x74e8ea95))
        std::memcpy(&scale,&*raw,sizeof(scale));
    const float value = float(price->base) * scale;
    if (!std::isfinite(value) || double(value) < std::numeric_limits<int>::min() ||
        double(value) > std::numeric_limits<int>::max()) throw std::runtime_error("Invalid item value");
    unsigned total = unsigned(int(value));
    for (auto [key,power] : grouping->properties)
        total += unsigned(power) * rules.number(0x6b,key,0xb28db889).value_or(0);
    const int cost = int(total);
    if (cost > 0 && rules.number(6,base,0x12a02374) == 7) return std::max(1,int(cost*.33));
    return cost;
}

InventoryChanges::Edit &InventoryChanges::edit(const InventoryItem &item)
{
    for (auto &entry : edits) if (entry.next.id == item.id) return entry;
    if (edits.size() >= 1024) throw UnsupportedScript("Inventory edit limit");
    return edits.emplace_back(Edit{item.material,item.stack,item,item.droppable});
}

std::vector<unsigned> &InventoryChanges::editBag(unsigned id,bool plot,const std::vector<unsigned> &items)
{
    for (auto &bag : bags) if (bag.owner == id && bag.plot == plot) return bag.next;
    if (bags.size() >= 256) throw UnsupportedScript("Inventory bag limit");
    return bags.emplace_back(Bag{id,plot,items,items}).next;
}

const std::vector<unsigned> &InventoryChanges::contents(unsigned id,bool plot,const ItemHolder &holder) const
{
    for (const auto &bag : bags) if (bag.owner == id && bag.plot == plot) return bag.next;
    return plot ? holder.plot : holder.backpack;
}

InventoryChanges::Equipment &InventoryChanges::editEquipment(unsigned owner,const ItemHolder &holder)
{
    for (auto &row : equipment) if (row.owner == owner) return row;
    if (equipment.size() >= 256) throw UnsupportedScript("Equipment edit limit");
    return equipment.emplace_back(Equipment{owner,holder.activeSet,holder.itemsScaled,holder.itemsScaled,
                                             holder.equipped,holder.equipped});
}

const std::vector<WornItem> &InventoryChanges::worn(unsigned owner,const ItemHolder &holder) const
{
    for (const auto &row : equipment) if (row.owner == owner) return row.next;
    return holder.equipped;
}

const InventoryItem *Inventory::find(unsigned id,const InventoryChanges *pending) const
{
    if (pending) for (const auto &entry : pending->edits)
        if (entry.next.id == id) return entry.erased ? nullptr : &entry.next;
    auto it = items.find(id);
    return it == items.end() ? nullptr : &it->second;
}

std::vector<unsigned> InventoryChanges::addedItems() const
{
    std::vector<unsigned> result;
    for (const auto &entry : edits)
        if (entry.created && !entry.erased) result.push_back(entry.next.id);
    return result;
}

std::vector<unsigned> InventoryChanges::removedItems() const
{
    std::vector<unsigned> result;
    for (const auto &entry : edits)
        if (!entry.created && entry.erased) result.push_back(entry.next.id);
    return result;
}

unsigned Inventory::insert(unsigned owner,InventoryItem value,InventoryChanges &pending,
                           const std::vector<std::pair<unsigned,bool>> &flags) const
{
    auto row = holders.find(owner);
    ensure(row != holders.end());
    const auto bagId = row->second.shared == ~0u ? owner : row->second.shared;
    const auto &holder = holders.at(bagId);
    const auto id = value.id;
    ensure(id != ~0u && id != module && id != area && !holders.count(id) && !items.count(id));
    for (const auto &edit : pending.edits) ensure(edit.next.id != id);
    ensure(value.stack >= 1 && (value.maximum <= 1 || value.stack <= value.maximum));
    if (value.base == 0x11 && !value.plot)
        throw UnsupportedScript("Currency item requires inventory money transfer");
    auto &bag = pending.editBag(bagId,value.plot,value.plot ? holder.plot : holder.backpack);
    auto at = bag.end();
    for (auto it = bag.begin(); it != bag.end(); ++it) {
        const auto &other = *find(*it,&pending);
        if (value.maximum > 1 && other.stack >= other.maximum) continue;
        if (!sameGroup(value,value.material,other,flags)) continue;
        if (value.maximum <= 1) { at = it; break; }
        if (value.grouping->infinite || other.grouping->infinite)
            throw UnsupportedScript("Infinite item merge");
        const int units = std::min(value.stack,other.maximum-other.stack);
        pending.edit(other).next.stack += units;
        value.stack -= units;
        if (!value.stack) return *it;
    }
    if (bag.size() >= 65536) throw UnsupportedScript("Inventory size limit");
    pending.edit(value).created = true;
    bag.insert(at,id);
    return id;
}

std::vector<unsigned> Inventory::list(unsigned owner, int mode, int base, std::string_view tag,
                                      bool backpackOnly,const InventoryChanges *pending) const
{
    std::vector<unsigned> result;
    const auto row = holders.find(owner);
    if (row == holders.end()) return result;
    const auto &actor = row->second;
    const bool creature = actor.type == OBJECT_TYPE_CREATURE;
    // GETITEMSININVENTORY handles creatures, placeables and stores only.
    // For the latter two it ignores the equipment and base type filters.
    if (!creature && actor.type != OBJECT_TYPE_PLACEABLE && actor.type != OBJECT_TYPE_STORE) return result;
    const auto bagId = actor.shared == ~0u ? owner : actor.shared;
    const auto &bag = holders.at(bagId);
    auto accept = [&](unsigned id) {
        const auto &item = *find(id,pending);
        if (creature && base && item.base != base) return;
        if (!tag.empty() && tag != item.tag) return;
        result.push_back(id);
    };
    if (creature && mode > 0)
        for (const auto &entry : pending ? pending->worn(owner,actor) : actor.equipped) accept(entry.id);
    if (!creature || mode != 2) {
        for (auto id : pending ? pending->contents(bagId,false,bag) : bag.backpack) accept(id);
        if (!creature || !backpackOnly)
            for (auto id : pending ? pending->contents(bagId,true,bag) : bag.plot) accept(id);
    }
    return result;
}

unsigned Inventory::first(unsigned owner, std::string_view tag,const InventoryChanges *pending) const
{
    unsigned result = ~0u;
    possessions(*this,owner,pending,[&](const auto &item) {
        if (item.tag != tag) return true;
        result = item.id;
        return false;
    });
    return result;
}

int Inventory::count(unsigned owner, std::string_view tag,const InventoryChanges *pending) const
{
    unsigned result = 0;
    possessions(*this,owner,pending,[&](const auto &item) {
        if (item.tag == tag) result += unsigned(item.quantity());
        return true;
    });
    return int(result);
}

bool Inventory::hasDroppable(unsigned owner,const InventoryChanges *pending) const
{
    bool found = false;
    possessions(*this,owner,pending,[&](const auto &item) {
        found = item.droppable;
        return !found;
    });
    return found;
}

void Inventory::setDroppable(unsigned id,bool value,InventoryChanges &pending) const
{
    const auto *item = find(id,&pending);
    if (item && item->droppable != value) pending.edit(*item).next.droppable = value;
}

void Inventory::setMaterial(unsigned id,int value,InventoryChanges &pending,
                            const std::vector<std::pair<unsigned,bool>> &flags,const Worksheets *rules) const
{
    const auto *item = find(id,&pending);
    if (!item) return;
    if (!item->traits || !item->traits->hasRunes) throw UnsupportedScript("Missing saved rune state");
    if (*item->traits->hasRunes) return;
    for (const auto &[owner,holder] : holders) {
        for (auto worn : pending.worn(owner,holder))
            if (worn.id == id) throw UnsupportedScript("Material requires equipment stat refresh");
        for (bool plot : {false,true}) {
            const auto &bag = pending.contents(owner,plot,holder);
            const auto it = std::find(bag.begin(),bag.end(),id);
            if (it == bag.end()) continue;
            if (holder.type == OBJECT_TYPE_STORE && !item->price && item->material != value)
                throw UnsupportedScript("Missing store pricing");
            int cost = 0;
            if (item->price) {
                if (!rules) throw UnsupportedScript("Missing item price worksheets");
                cost = item->calculateCost(*rules,value);
            }
            // ListItemLocation::ReAddItem removes the entry and inserts
            // before the first matching group, even for unchanged values.
            auto next = bag;
            next.erase(next.begin() + (it-bag.begin()));
            auto at = next.end();
            int remaining = item->stack;
            const bool stackable = item->maximum > 1;
            std::vector<std::pair<unsigned,int>> stacks;
            for (auto candidate=next.begin(); candidate!=next.end(); ++candidate) {
                const auto &other = *find(*candidate,&pending);
                if (stackable && other.maximum <= other.stack) continue;
                if (!sameGroup(*item,value,other,flags)) continue;
                if (!stackable) { at = candidate; break; }
                if (item->grouping->infinite || other.grouping->infinite)
                    throw UnsupportedScript("Infinite item merge");
                const int amount = std::min(remaining,other.maximum-other.stack);
                stacks.emplace_back(other.id,other.stack+amount);
                remaining -= amount;
                if (!remaining) break;
            }
            const bool merged = stackable && !remaining;
            if (!merged) next.insert(at,id);
            if (item->material == value && next == bag && stacks.empty() &&
                (!item->price || cost == item->price->current)) return;
            auto &update = pending.edit(*item);
            update.next.material = value;
            if (update.next.price) update.next.price->current = cost;
            update.next.stack = remaining;
            update.erased = merged;
            for (auto [target,size] : stacks) pending.edit(*find(target,&pending)).next.stack = size;
            pending.editBag(owner,plot,bag) = std::move(next);
            return;
        }
    }
    throw UnsupportedScript("Missing item location");
}

std::vector<InventoryRemoval> Inventory::removeByTag(unsigned owner,std::string_view tag,int count,
                                                      InventoryChanges &pending) const
{
    std::vector<InventoryRemoval> removed;
    auto found = holders.find(owner);
    if (found == holders.end() || count == 0 || count < -1) return removed;
    const auto &actor = found->second;
    const auto bagId = actor.shared == ~0u ? owner : actor.shared;
    const auto &holder = holders.at(bagId);
    auto take = [&](bool plot) {
        const auto &bag = pending.contents(bagId,plot,holder);
        int taken = 0;
        // The original iterator owns a copy of the list. Mutations cannot
        // cause its next step to skip the item following a removed stack.
        for (auto id : bag) {
            if (taken >= count && count != -1) break;
            const auto &item = *find(id,&pending);
            if (item.tag != tag) continue;
            if (!item.grouping) throw UnsupportedScript("Missing inventory stock flags");
            if (item.grouping->infinite) throw UnsupportedScript("Infinite stock removal");
            const int amount = count == -1 ? item.stack : std::min(item.stack,count-taken);
            if (amount < 1 || amount > std::numeric_limits<int>::max()-taken)
                throw UnsupportedScript("Invalid inventory stack");
            removed.push_back({bagId,id,amount,amount < item.stack});
            taken += amount;
        }
        return taken;
    };
    const int backpack = take(false);
    if (actor.type == OBJECT_TYPE_CREATURE || actor.type == OBJECT_TYPE_PARTY) {
        // Inventory::RemoveByTag passes the original request to the plot
        // list. Its reported count remains the backpack subtotal.
        if (count == -1 || backpack < count) take(true);
        if (backpack < count) for (auto worn : pending.worn(owner,actor))
            if (find(worn.id,&pending)->tag == tag) throw UnsupportedScript("Removal requires unequip action");
    }
    for (const auto &op : removed) {
        auto &edit = pending.edit(*find(op.item,&pending));
        edit.next.stack -= op.count;
        edit.erased = !op.split;
        for (bool plot : {false,true}) {
            const auto &bag = pending.contents(op.owner,plot,holder);
            const auto pos = std::find(bag.begin(),bag.end(),op.item);
            if (pos == bag.end()) continue;
            const auto index = pos-bag.begin();
            auto &next = pending.editBag(op.owner,plot,bag);
            if (edit.erased) next.erase(next.begin()+index);
            break;
        }
    }
    return removed;
}

bool Inventory::unequip(unsigned owner,unsigned id,const AreaContext &context,AreaEffects &effects,
                        InventoryChanges &pending,const std::function<void(WornItem)> &onRemoved) const
{
    const auto *item=find(id,&pending);
    const auto actor=holders.find(owner);
    if (!item || actor==holders.end() || actor->second.type!=OBJECT_TYPE_CREATURE) return false;
    const auto &holder=actor->second;
    const auto &worn=pending.worn(owner,holder);
    const auto found=std::find_if(worn.begin(),worn.end(),[=](WornItem slot) { return slot.id==id; });
    if (found==worn.end()) return false;
    const auto slot=*found;
    const auto index=found-worn.begin();
    // A launcher or a stack of default ammunition can create or destroy
    // an ammo object. It cannot be represented as a simple bag transfer.
    if (!context.worksheets || slot.slot==INVENTORY_SLOT_RANGEDAMMO ||
        context.worksheets->number(6,item->base,0xe6203b7e).value_or(0) || item->maximum>1)
        throw UnsupportedScript("Equipment transfer requires ammunition or stack handling");
    const auto bagId=holder.shared==~0u ? owner : holder.shared;
    if (bagId==party && item->ability && item->ability!=200000)
        throw UnsupportedScript("Equipment transfer requires party item ability update");
    const auto &bag=holders.at(bagId);
    const bool placed=context.templateInventory==this;
    const auto &limits=placed ? effects.templateCapacities : effects.capacities;
    int capacity=bag.capacity;
    for (const auto &[key,value] : limits) if (key==bagId) capacity=value;
    if (capacity>=0 && pending.contents(bagId,false,bag).size()>=unsigned(capacity)) return false;
    auto &next=pending.editEquipment(owner,holder).next;
    next.erase(next.begin()+index);
    onRemoved(slot);

    // Moving an existing item preserves its object ID. Re-read the
    // staged item and bag after nested removal events.
    item=find(id,&pending);
    if (!item) throw UnsupportedScript("Missing unequipped item");
    auto &items=pending.editBag(bagId,false,bag.backpack);
    if (items.size()>=65536) throw UnsupportedScript("Inventory size limit");
    const auto &flags=placed ? effects.templateIndestructible : effects.indestructible;
    auto group=std::find_if(items.begin(),items.end(),[&](unsigned other) {
        return sameGroup(*item,item->material,*find(other,&pending),flags);
    });
    items.insert(group,id);
    return true;
}

unsigned Inventory::equipped(unsigned owner, unsigned slot, unsigned set,const InventoryChanges *pending) const
{
    const auto row = holders.find(owner);
    if (row == holders.end() || row->second.type != OBJECT_TYPE_CREATURE) return ~0u;
    const auto &actor = row->second;
    auto get = [&](unsigned key, unsigned weaponSet) {
        for (const auto &entry : pending ? pending->worn(owner,actor) : actor.equipped)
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
    ensure(approvals.size() <= 4096);
    for (const auto &[id,entry] : approvals)
        ensure(id != ~0u && entry.level >= -100 && entry.level <= 100 &&
               entry.literal.size() <= 4096 && entry.literal.find('\0') == std::string::npos);
    std::set<unsigned> used;
    auto consume = [&](unsigned id) {
        ensure(id != ~0u && id != module && id != area && !holders.count(id));
        ensure(used.insert(id).second && items.count(id) && items.at(id).id == id);
        const auto &item = items.at(id);
        if (item.grouping) {
            const auto &properties = item.grouping->properties;
            ensure(properties.size() <= 1024);
            for (size_t i=1; i<properties.size(); ++i)
                ensure(properties[i-1].first < properties[i].first);
        }
    };
    for (const auto &[owner,row] : holders) {
        ensure(owner != ~0u && owner != module && owner != area);
        const bool creature = row.type == OBJECT_TYPE_CREATURE;
        ensure(creature || row.type == OBJECT_TYPE_PLACEABLE || row.type == OBJECT_TYPE_STORE ||
               (owner == party && row.type == OBJECT_TYPE_PARTY));
        ensure(row.shared == ~0u || (creature && row.shared == party &&
               row.backpack.empty() && row.plot.empty()));
        ensure(row.activeSet < 2 && (creature || row.equipped.empty()));
        ensure(std::isfinite(row.roam.radius) && std::isfinite(row.roam.center.x) &&
               std::isfinite(row.roam.center.y) && std::isfinite(row.roam.center.z));
        ensure(creature || (row.roam.center == ScriptVector{} && !row.roam.radius &&
                            !row.roam.timerMs && !row.roam.returning));
        ensure(creature || (!row.eventScript && row.disabledEvents.empty() && !row.orientation &&
                            !row.combatantType && (!row.rank || row.type==OBJECT_TYPE_PLACEABLE) &&
                            !row.classRanks && !row.orders &&
                            !row.plotObject && !row.packageAI && !row.gore && !row.tactics &&
                            !row.templateWeaponsDrawn && !row.noPermanentDeath && !row.pooledCreature &&
                            !row.itemsScaled && !row.statue && row.controllable && !row.money && row.bodyBagId == ~0u &&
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
                                const std::vector<std::pair<unsigned,int>> &capacities,
                                const InventoryChanges &pending) const
{
    for (const auto &entry : changes) ensure(items.count(entry.first) || find(entry.first,&pending));
    for (auto [id,value] : capacities)
        ensure(holders.count(id) && holders.at(id).shared == ~0u && value >= 1 && value <= 125);
    for (const auto &entry : pending.edits) {
        const auto *item = find(entry.next.id);
        if (entry.created) {
            ensure(!item && entry.next.id != module && entry.next.id != area &&
                   !holders.count(entry.next.id) && entry.next.id != ~0u);
            continue;
        }
        ensure(item && item->material == entry.material && item->stack == entry.stack &&
               item->droppable == entry.droppable &&
               item->resource == entry.next.resource && item->tag == entry.next.tag);
    }
    for (const auto &bag : pending.bags) {
        const auto holder = holders.find(bag.owner);
        ensure(holder != holders.end());
        const auto &now = bag.plot ? holder->second.plot : holder->second.backpack;
        ensure(now == bag.original && bag.next.size() <= 65536);
    }
    for (const auto &gear : pending.equipment) {
        const auto holder = holders.find(gear.owner);
        ensure(holder != holders.end() && holder->second.type == OBJECT_TYPE_CREATURE &&
               holder->second.equipped == gear.original && holder->second.activeSet == gear.activeSet &&
               holder->second.itemsScaled == gear.wasScaled);
    }
}

void Inventory::apply(const std::vector<std::pair<unsigned,bool>> &changes,
                      const std::vector<std::pair<unsigned,int>> &capacities,
                      const InventoryChanges &pending)
{
    validateChanges(changes,capacities,pending);
    for (auto [id,value] : capacities) holders.at(id).capacity = value;
    for (const auto &entry : pending.edits) {
        if (entry.erased) items.erase(entry.next.id);
        else if (entry.created) items.emplace(entry.next.id,entry.next);
        else {
            auto &item = items.at(entry.next.id);
            item.material = entry.next.material;
            item.stack = entry.next.stack;
            item.droppable = entry.next.droppable;
            item.price = entry.next.price;
        }
    }
    for (auto [id,flag] : changes)
        if (auto found = items.find(id); found != items.end()) found->second.indestructible = flag;
    for (const auto &bag : pending.bags) {
        auto &holder = holders.at(bag.owner);
        auto &target = bag.plot ? holder.plot : holder.backpack;
        target.assign(bag.next.begin(),bag.next.end());
    }
    for (const auto &gear : pending.equipment) {
        auto &holder = holders.at(gear.owner);
        holder.equipped = gear.next;
        holder.itemsScaled = gear.scaled;
    }
}
} // namespace dao::vita::campaign
