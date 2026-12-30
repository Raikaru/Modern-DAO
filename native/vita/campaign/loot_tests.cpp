#include "loot.h"
#include "area.h"
#include "Game/ScriptConstants.h"
#include <cstdio>
#include <limits>

namespace {
using namespace dao::vita::campaign;

void check(bool valid,const char *message)
{
    if (!valid) throw std::runtime_error(message);
}

Inventory inventory()
{
    Inventory data;
    data.module = 2;
    data.area = 3;
    data.party = 4;
    auto &party = data.holders[4];
    party.type = ScriptConst::OBJECT_TYPE_PARTY;
    party.capacity = 1;
    return data;
}

InventoryItem &item(Inventory &state,unsigned id,std::string name,int stack = 0)
{
    auto &entry = state.items[id];
    entry.id = id;
    entry.tag = std::move(name);
    entry.base = 3;
    entry.stack = stack ? stack : 1;
    entry.maximum = stack ? 10 : 1;
    entry.droppable = true;
    entry.grouping.emplace();
    return entry;
}

void transfer(bool saved)
{
    auto global = inventory();
    auto placed = inventory();
    auto &source = saved ? global : placed;
    auto &from = source.holders[9];
    from.type = ScriptConst::OBJECT_TYPE_CREATURE;
    from.money = 37;
    from.backpack = {11,12,13};
    from.plot = {14};
    from.equipped = {{15,1,0},{16,1,1}};
    auto &bag = global.holders[4];
    bag.backpack = {10};
    item(global,10,"potion",8);
    item(source,11,"sword");
    item(source,12,"potion",5);
    item(source,13,"coin",9).base = 0x11;
    item(source,14,"letter").plot = true;
    item(source,15,"armor");
    item(source,16,"flame").droppable = false;
    global.validate();
    placed.validate();
    std::optional<int> money = 4;
    const auto one = takeDrops(source,9,global,money,2);
    check(one.full && one.changed() && !one.depleted() && one.copper == 46 && money == 50,
          "Copper and partial loot");
    check(one.moves.size() == 3 && one.moves.at(0).source == 12 && one.moves.at(0).destination == 10 &&
          one.moves.at(0).remainder == 3 && one.moves.at(1).destination == ~0u &&
          one.moves.at(2).destination == 14,"Only surviving item IDs receive events");
    check(from.backpack == std::vector<unsigned>{11,12} && from.plot.empty() &&
          !from.money && from.equipped.size() == 2 && !source.items.count(13),
          "Insufficient room preserves equipment and remainder");
    check(global.items.at(10).stack == 10 && source.items.at(12).stack == 3 &&
          bag.plot == std::vector<unsigned>{14} && bag.backpack == std::vector<unsigned>{10},
          "Plot items bypass backpack capacity");
    global.validate();
    placed.validate();
    const auto retry = takeDrops(source,9,global,money,2);
    check(!retry.changed() && retry.full && money == 50,"Full bag retries do not duplicate copper");
    bag.capacity = 4;
    const auto two = takeDrops(source,9,global,money,3);
    check(two.depleted() && !two.unsupported && two.moves.size() == 3 &&
          bag.backpack == std::vector<unsigned>{10,11,12,15} && global.items.at(12).stack == 3,
          "Inventory then equipment at original IDs");
    check(from.backpack.empty() && from.equipped == std::vector<WornItem>{{16,1,1}} &&
          !source.hasDroppable(9) && money == 50,"Non-droppable gear remains on the owner");
    global.validate();
    placed.validate();
}

void preflight()
{
    auto global = inventory();
    auto &from = global.holders[8];
    from.type = ScriptConst::OBJECT_TYPE_CREATURE;
    from.backpack = {20,21};
    from.money = 1;
    item(global,20,"ore",2);
    item(global,21,"ore",4);
    std::optional<int> money;
    auto reject = [&](unsigned capacity) {
        bool threw = false;
        try { takeDrops(global,8,global,money,capacity); }
        catch (const UnsupportedScript &) { threw = true; }
        check(threw && from.money == 1 && from.backpack.size() == 2 &&
              global.holders.at(4).backpack.empty() && global.items.at(20).stack == 2,
              "Failed preflight must not remove items");
    };
    reject(2);
    money = std::numeric_limits<int>::max();
    reject(2);
    money = 0;
    reject(1);
    const auto taken = takeDrops(global,8,global,money,2);
    check(taken.depleted() && taken.moves.at(1).destination == 20 && global.items.at(20).stack == 6 &&
          !global.items.count(21) && money == 1,"Merge on first pickup");
    item(global,22,"recipe").base = 0x6c;
    from.backpack = {22};
    const auto blocked = takeDrops(global,8,global,money,2);
    check(!blocked.changed() && blocked.unsupported && !blocked.depleted() && global.items.count(22),
          "Unavailable recipe cannot disappear");
    global.validate();
}
} // namespace

int main() try
{
    transfer(true);
    transfer(false);
    preflight();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
