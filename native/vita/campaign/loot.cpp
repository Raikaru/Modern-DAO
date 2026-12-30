#include "loot.h"
#include "area.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <limits>
#include <set>

namespace dao::vita::campaign {
namespace {
void require(bool valid,const char *message)
{
    if (!valid) throw UnsupportedScript(message);
}

void removeClaimed(ItemHolder &holder,const std::set<unsigned> &claimed)
{
    for (auto *list : {&holder.backpack,&holder.plot})
        list->erase(std::remove_if(list->begin(),list->end(),
            [&](unsigned id) { return claimed.count(id); }),list->end());
    auto &gear = holder.equipped;
    gear.erase(std::remove_if(gear.begin(),gear.end(),
        [&](WornItem slot) { return claimed.count(slot.id); }),gear.end());
}
} // namespace

LootResult takeDrops(Inventory &source,unsigned owner,Inventory &party,
                     std::optional<int> &balance,std::size_t eventCapacity)
{
    const auto from = source.holders.find(owner);
    const auto to = party.holders.find(party.party);
    require(from != source.holders.end() && from->second.type == ScriptConst::OBJECT_TYPE_CREATURE &&
            from->second.shared == ~0u && owner != party.party,"Invalid loot source");
    require(to != party.holders.end() && to->second.type == ScriptConst::OBJECT_TYPE_PARTY &&
            to->second.shared == ~0u,"Missing loot destination");
    auto &corpse = from->second;
    auto &bag = to->second;

    // Copy only the party's two item lists, never all saved creatures.
    // Scratch also keeps ID ownership unambiguous when both sides share
    // a DVO and an incoming ID still belongs to its original holder.
    Inventory scratch;
    scratch.area = party.area;
    scratch.module = party.module;
    auto &next = scratch.holders[party.party];
    next.backpack = bag.backpack;
    next.plot = bag.plot;
    for (auto *list : {&next.backpack,&next.plot})
        for (unsigned id : *list) scratch.items.emplace(id,party.items.at(id));

    LootResult result;
    std::set<unsigned> claimed;
    auto coins = [&](int amount) {
        require(amount >= 0 && amount <= std::numeric_limits<int>::max()-result.copper,
                "Invalid loot amount");
        result.copper += amount;
    };
    auto transfer = [&](unsigned id) {
        const auto &item = source.items.at(id);
        if (!item.droppable) return;
        require(item.id == id && !party.holders.count(id) && !scratch.items.count(id) &&
                (&source == &party || !party.items.count(id)) && claimed.insert(id).second,
                "Conflicting loot item ID");
        if (item.base == 0x11 && !item.plot) {
            // Inventory::Add converts currency to copper, without an item
            // or InventoryAdded callback, even when the backpack is full.
            coins(item.stack);
            result.moves.push_back({id,~0u,0,item.tag});
            return;
        }
        if (item.base == 0x6c || (item.ability && item.ability != 200000)) {
            // Recipes and item-granted abilities need separate source data.
            // Leave these on the body rather than losing an unlock.
            claimed.erase(id);
            result.unsupported = true;
            return;
        }

        InventoryChanges changes;
        unsigned recipient = scratch.insert(party.party,item,changes);
        int remainder = 0;
        if (!item.plot && bag.capacity >= 0 && next.backpack.size() >= unsigned(bag.capacity)
            && recipient == id) {
            // Take All continues to later stacks and plot entries when a
            // slot cannot be added. Keep any units that fit existing stacks.
            result.full = true;
            claimed.erase(id);
            remainder = scratch.find(id,&changes)->stack;
            if (remainder == item.stack) return;
            for (unsigned old : next.backpack)
                if (scratch.find(old,&changes)->stack > scratch.items.at(old).stack) recipient = old;
            require(recipient != id,"Missing loot stack recipient");
        }
        require(eventCapacity != 0,"Loot exceeds event queue capacity");
        --eventCapacity;
        scratch.apply({},{},changes);
        if (remainder) {
            // A residual stack is appended by Inventory::insert.
            require(next.backpack.back() == id,"Invalid loot stack remainder");
            next.backpack.pop_back();
            scratch.items.erase(id);
        }
        result.moves.push_back({id,recipient,remainder,item.tag});
    };

    // CCCreature::MoveLootToBag processes inventory before worn gear.
    for (unsigned id : corpse.backpack) transfer(id);
    for (unsigned id : corpse.plot) transfer(id);
    for (auto slot : corpse.equipped) transfer(slot.id);
    if (corpse.money > 0) coins(corpse.money);
    if (result.copper)
        require(balance && *balance <= std::numeric_limits<int>::max()-result.copper,
                "Invalid party balance for loot");

    // Publish via node transfer. Existing party items retain their object
    // identity. Only a stack count can change on an already owned item.
    removeClaimed(corpse,claimed);
    for (const auto &move : result.moves) {
        if (move.remainder) source.items.at(move.source).stack = move.remainder;
        else source.items.erase(move.source);
    }
    party.items.merge(scratch.items);
    for (const auto &[id,item] : scratch.items) party.items.at(id).stack = item.stack;
    bag.backpack.swap(next.backpack);
    bag.plot.swap(next.plot);
    if (result.copper) {
        *balance += result.copper;
        if (corpse.money > 0) corpse.money = 0;
    }
    return result;
}
} // namespace dao::vita::campaign
