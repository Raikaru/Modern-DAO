#include "detail.h"
#include "../campaign/inventory_io.h"
#include "../campaign/character.h"
#include "../world/area.h"
#include "Game/ScriptConstants.h"
#include <algorithm>
#include <set>

namespace dao::vita::creation {
namespace detail {
namespace {
using namespace campaign;
using binary::require;

// Each serialized UTC has its own local ID space. The first three
// numbers stand for module, area and party, exactly as in DVT.
void validate(const Inventory &source, bool creature)
{
    source.validate();
    require(source.module == 0 && source.area == 1 && source.party == 2);
    const auto &bag = source.holders.at(2);
    require(bag.capacity == 96 && bag.shared == ~0u && bag.plot.empty());
    if (creature) {
        require(source.holders.size() == 2 && source.templateActors.size() == 1);
        const auto &holder = source.holders.at(localHero);
        const auto &actor = source.templateActors.at(localHero);
        require(holder.type == ScriptConst::OBJECT_TYPE_CREATURE && holder.shared == 2 &&
                holder.eventScript && world::resourceName(*holder.eventScript) &&
                holder.rank && holder.classRanks && holder.classRanks->empty() &&
                !holder.orders && !holder.tactics && holder.combatantType && holder.packageAI &&
                holder.plotObject && holder.templateWeaponsDrawn && !holder.equipped.empty());
        require(actor.id == localHero && actor.appearance && actor.gender >= male &&
                actor.gender <= female && actor.team && actor.immortal && actor.stealth &&
                unsigned(*actor.stealth) <= 255 && world::resourceName(actor.resource) &&
                !actor.tag.empty() && actor.abilities.size() <= 512);
    } else {
        require(source.holders.size() == 1 && source.templateActors.empty() &&
                bag.backpack.size() == recipes.size());
        for (unsigned i = 0; i < recipes.size(); ++i)
            require(source.items.at(bag.backpack[i]).resource == recipes[i]);
    }
    unsigned next = firstItem;
    require(source.items.size() <= 256);
    for (const auto &[id,value] : source.items)
        require(id == next++ && world::resourceName(value.resource) && value.stack > 0 &&
                value.traits && value.grouping && value.price);
}
} // namespace

Bytes encode(const Assets &assets)
{
    binary::Writer out;
    out.number(magic);
    out.number(0);
    out.count(assets.names);
    for (const auto &[id,text] : assets.names) {
        out.number(id);
        out.write(text);
    }
    for (const auto &list : assets.presets) {
        out.count(list);
        for (const auto &resource : list) out.write(resource);
    }
    out.count(assets.gear);
    for (const auto &[name,source] : assets.gear) {
        validate(source,true);
        const auto &actor = source.templateActors.at(localHero);
        require(name == actor.resource);
        out.write(name);
        out.write(actor.tag);
        out.number(*actor.appearance);
        out.number(actor.gender);
        out.number(actor.race);
        out.number(*actor.team);
        out.number(*actor.immortal);
        out.number(*actor.stealth);
        out.count(actor.abilities);
        for (auto id : actor.abilities) out.number(id);
        binary::putInventory(out,source);
    }
    validate(assets.recipes,false);
    binary::putInventory(out,assets.recipes);
    return std::move(out.bytes);
}

Assets decode(const Bytes &bytes, const std::vector<Origin> &origins)
{
    require(bytes.size() <= (1u << 20));
    binary::Reader in{bytes};
    require(in.number() == magic && in.number() == 0);
    Assets assets;
    std::set<unsigned> names;
    std::set<std::string> needed(temporary.begin(),temporary.end());
    for (const auto &origin : origins) {
        names.insert(origin.maleName);
        names.insert(origin.femaleName);
        needed.insert(origin.resource);
    }
    require(in.number() == names.size());
    for (auto id : names) {
        require(in.number() == id);
        auto name = in.read<std::string>(128);
        require(validName(name));
        assets.names.emplace(id,std::move(name));
    }
    for (unsigned index = 0; index < assets.presets.size(); ++index) {
        auto &list = assets.presets[index];
        for (auto n = in.count(64,1); n; --n) {
            auto resource = in.text();
            require(world::resourceName(resource) && resource.compare(0,3,index ? "ef_" : "em_") == 0 &&
                    std::find(list.begin(),list.end(),resource) == list.end());
            list.push_back(std::move(resource));
        }
    }
    require(in.number() == needed.size());
    for (const auto &resource : needed) {
        require(in.text() == resource);
        Actor actor;
        actor.id = localHero;
        actor.resource = resource;
        actor.tag = in.text();
        actor.appearance = in.number();
        actor.gender = int(in.count(female,male));
        actor.race = int(in.count(255));
        actor.team = int(in.number());
        actor.immortal = in.count(1) != 0;
        actor.stealth = int(in.count(255));
        for (auto n = in.count(512); n; --n) actor.abilities.push_back(int(in.number()));
        auto source = binary::getInventory(in,0,1);
        source.templateActors.emplace(localHero,std::move(actor));
        validate(source,true);
        assets.gear.emplace(resource,std::move(source));
    }
    assets.recipes = binary::getInventory(in,0,1);
    validate(assets.recipes,false);
    require(in.pos == bytes.size());
    return assets;
}
} // namespace detail

using detail::check;

namespace {
// ItemLocation::LoadItemsFromTemplate inserts individual entries in
// order. Repeated, identical UTC entries can share an existing stack.
// Only coalesce exact instances of the same UTI, never equipped items.
void loadBag(campaign::Inventory &live, std::vector<unsigned> &bag,
             const std::map<unsigned,unsigned> &allocated)
{
    std::vector<unsigned> loaded;
    for (auto local : bag) {
        const auto id = allocated.at(local);
        auto &value = live.items.at(id);
        if (value.maximum > 1 && value.grouping && !value.grouping->infinite) {
            for (auto existing : loaded) {
                auto &other = live.items.at(existing);
                if (other.resource != value.resource || other.stack >= value.maximum ||
                    !other.grouping || other.grouping->infinite ||
                    other.droppable != value.droppable ||
                    other.traits->stealable != value.traits->stealable) continue;
                const int moved = std::min(value.stack,value.maximum-other.stack);
                other.stack += moved;
                value.stack -= moved;
                if (!value.stack) break;
            }
        }
        if (value.stack) loaded.push_back(id);
        else live.items.erase(id);
    }
    bag = std::move(loaded);
}
} // namespace

campaign::Actor initialHero(const Rules &rules, unsigned id)
{
    check(rules.data && id != ~0u,"Invalid initial hero");
    auto hero = rules.data->assets.gear.at("default_player").templateActors.at(detail::localHero);
    hero.id = id;
    return hero;
}

Result materialize(const Rules &rules, const std::string &resource, const ObjectIds &ids)
{
    std::set<unsigned> used{ids.module,ids.area,ids.hero,ids.party,~0u};
    check(rules.data && ids.allocate && used.size() == 5,"Invalid creation object IDs");
    const auto &source = rules.data->assets.gear.at(resource);
    Result result;
    result.identity = {0,0,0,0,{},{},0};
    result.actor = source.templateActors.at(detail::localHero);
    result.actor.id = ids.hero;
    auto &live = result.inventory;
    live.module = ids.module;
    live.area = ids.area;
    live.party = ids.party;
    auto &party = live.holders[ids.party] = source.holders.at(source.party);
    auto &hero = live.holders[ids.hero] = source.holders.at(detail::localHero);
    hero.shared = ids.party;
    std::map<unsigned,unsigned> allocated;
    for (const auto &[local,value] : source.items) {
        const auto id = ids.allocate();
        check(used.insert(id).second,"Duplicate creation item ID");
        allocated.emplace(local,id);
        auto &copy = live.items[id] = value;
        copy.id = id;
    }
    for (auto &slot : hero.equipped) slot.id = allocated.at(slot.id);
    loadBag(live,party.backpack,allocated);
    loadBag(live,party.plot,allocated);
    live.validate();
    return result;
}

Result begin(const Rules &rules, const ObjectIds &ids)
{
    auto result = materialize(rules,"default_player",ids);
    campaign::CreationState initial(std::move(result.actor),std::move(result.inventory));
    result.actor = std::move(initial.actor);
    result.inventory = std::move(initial.inventory);
    return result;
}

campaign::InventoryItem item(const Rules &rules, const std::string &resource, unsigned id)
{
    check(rules.data && id != ~0u,"Invalid creation recipe");
    const auto &templates = rules.data->assets.recipes.items;
    for (const auto &entry : templates) if (entry.second.resource == resource) {
        auto copy = entry.second;
        copy.id = id;
        return copy;
    }
    throw std::runtime_error("Unknown creation recipe");
}
} // namespace dao::vita::creation
