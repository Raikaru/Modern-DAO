#include "actor_templates.h"
#include "area.h"
#include "pack_io.h"
#include "worksheets.h"
#include "world/area.h"
#include "Game/ScriptConstants.h"

#include <cstdio>
#include <fstream>

namespace {
using namespace dao::vita;
using namespace dao::vita::campaign;
using namespace ScriptConst;
using placement::localId;

void check(bool ok,const char *message)
{
    if (!ok) throw std::runtime_error(message);
}
template<class F> void reject(F f)
{
    try { f(); } catch (const std::runtime_error &) { return; }
    throw std::runtime_error("Unexpected placement acceptance");
}

void synthetic()
{
    world::Area area;
    auto text = [&](std::string value) {
        auto offset = unsigned(area.strings.size());
        area.strings.insert(area.strings.end(),value.begin(),value.end());
        area.strings.push_back(0);
        return offset;
    };
    area.layout = text("layout");
    area.objects.emplace_back().resource = text("sample");
    auto source = placement::emptyInventory();
    auto empty = placement::encode(area,source);
    check(empty.size() >= 64 && templateInventory(empty,area,0,1,2,localId,[]{ return 0u; })
          .templateActors.empty(),"Empty area roundtrip");
    area.objects.emplace_back().type = world::Type::waypoint;
    for (unsigned i : {2u,3u}) {
        auto &placed = area.objects.emplace_back();
        placed.type = world::Type::creature;
        placed.record = 200+i;
        placed.resource = text("guard");
        placed.appearance = 104;
        placed.tag = text("guard_tag");
        placed.script = text("guard_script");
        auto &behavior = area.behaviors.emplace_back();
        behavior.index = i;
        behavior.race = 3;
        behavior.rank = 2;
        behavior.conversation = text("guard_dialog");
        const auto id = localId(i);
        auto &holder = source.holders[id];
        holder.type = OBJECT_TYPE_CREATURE;
        holder.rank = 2;
        holder.packageAI = 4;
        holder.combatantType = CREATURE_TYPE_COMBATANT;
        holder.classRanks.emplace();
        holder.eventScript = "guard_script";
        holder.templateWeaponsDrawn = i == 2;
        holder.plotObject = false;
        holder.nameId = 42;
        auto &actor = source.templateActors[id];
        actor.id = id;
        actor.resource = "guard";
        actor.appearance = placed.appearance;
        actor.race = 3;
        actor.team = -1;
        actor.gender = 1;
        actor.stealth = 0;
        actor.immortal = false;
        actor.abilities = {1234};
        for (unsigned n : {0u,1u,2u,3u}) {
            auto key = localId(4 + (i-2)*4 + n);
            auto &item = source.items[key];
            item.id = key;
            item.resource = "equipment";
            item.tag = "gear";
            if (n < 2) holder.equipped.push_back({key,INVENTORY_SLOT_MAIN,n});
            else if (n == 2) holder.backpack.push_back(key);
            else {
                item.plot = true;
                holder.plot.push_back(key);
            }
        }
    }
    const auto bytes = placement::encode(area,source);
    unsigned next = 0, visited = 0;
    auto resolve = [&](unsigned index) {
        ++visited;
        return index == 2 ? 17u : ~0u;
    };
    auto allocate = [&] {
        check(visited == 2,"Item allocated before placement IDs were reserved");
        return next++;
    };
    auto live = templateInventory(bytes,area,11,12,13,resolve,allocate);
    const auto &holder = live.holders.at(17);
    const auto &actor = live.templateActors.at(17);
    check(next == 4 && live.items.size() == 4 && live.holders.size() == 2 &&
          live.templateActors.size() == 1 && actor.id == 17 && actor.team == -1 &&
          actor.abilities == std::vector<int>{1234} && actor.tag == "guard_tag" &&
          actor.conversation == "guard_dialog" && actor.saved.empty() && actor.activeModals &&
          actor.autoLevel == 0 && actor.canLevelUp == false && holder.nameId == 42 &&
          holder.templateWeaponsDrawn == true && holder.eventScript == "guard_script" &&
          holder.orders && holder.orders->subactions && holder.tactics &&
          live.equipped(17,INVENTORY_SLOT_MAIN) == 0 &&
          live.equipped(17,INVENTORY_SLOT_MAIN,1) == 1 &&
          holder.backpack == std::vector<unsigned>{2} && holder.plot == std::vector<unsigned>{3},
          "Live loadout binding or saved actor exclusion");
    // Reject bad pairings before consulting the host's ID allocator.
    visited = 0;
    auto bad = bytes;
    bad.push_back(0);
    reject([&]{ templateInventory(bad,area,11,12,13,resolve,allocate); });
    bad.resize(bytes.size()-1);
    reject([&]{ templateInventory(bad,area,11,12,13,resolve,allocate); });
    ++area.objects[3].record;
    reject([&]{ templateInventory(bytes,area,11,12,13,resolve,allocate); });
    --area.objects[3].record;
    check(!visited && next == 4,"Bad placement consumed live IDs");
    reject([&]{ templateInventory(bytes,area,11,12,13,[](unsigned){ return 17u; },allocate); });
    reject([&]{ templateInventory(bytes,area,11,12,13,resolve,[]{ return 17u; }); });
    reject([&]{ templateInventory(bytes,area,11,12,13,resolve,[]{ return 13u; }); });
    reject([&]{ templateInventory(bytes,area,11,12,13,resolve,[]{ return 0u; }); });
    source.holders.at(localId(2)).orders.emplace();
    reject([&]{ placement::encode(area,source); });
}

void original(const char *path, const char *areas, const char *rulesPath, const char *resource)
{
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    auto size = input.tellg();
    check(size >= 64 && size <= binary::maximumSize,"Invalid placement file length");
    binary::Bytes bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    check(bool(input.read(reinterpret_cast<char *>(bytes.data()),size)),"Template read failure");
    auto area = world::Area::read(areas,resource);
    Worksheets rules(rulesPath);
    // Actor IDs and item IDs deliberately occupy different ranges from
    // the pack. Bind the first item to zero, a legal live object ID.
    unsigned next = 0;
    auto live = templateInventory(bytes,area,100000,100001,100002,
        [](unsigned index){ return 200000+index; },[&]{ return next++; });
    AreaContext context;
    context.templateInventory = &live;
    context.worksheets = &rules;
    unsigned equipped = 0, ranged = 0, drawn = 0, abilities = 0;
    for (const auto &[id,actor] : live.templateActors) {
        auto setup = AttackSetup::load(context,id);
        const auto &holder = live.holders.at(id);
        check(actor.id == id && context.holder(id) == &holder &&
              context.actorData(id) == &actor && holder.eventScript &&
              *holder.eventScript == area.text(area.objects.at(id-200000).script),
              "Actor activation changed event handler");
        for (auto worn : holder.equipped) {
            check(live.find(worn.id) && live.find(worn.id)->id == worn.id,"Unbound equipment");
            if (worn.slot == INVENTORY_SLOT_MAIN && worn.set == holder.activeSet)
                check(setup.mainHand == worn.id,"Incorrect combat weapon");
        }
        equipped += setup.mainHand != ~0u;
        ranged += setup.ranged;
        drawn += *holder.templateWeaponsDrawn;
        abilities += unsigned(actor.abilities.size());
    }
    for (const auto &[id,item] : live.items)
        check(id == item.id && item.price && item.calculateCost(rules,item.material) == item.price->current,
              "Item price mismatch");
    std::printf("actors=%zu items=%zu abilities=%u main_hand=%u ranged=%u drawn=%u\n",
                live.templateActors.size(),live.items.size(),abilities,equipped,ranged,drawn);
}
} // namespace

int main(int argc,char **argv) try
{
    if (argc == 1) synthetic();
    else if (argc == 5) original(argv[1],argv[2],argv[3],argv[4]);
    else return 2;
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
