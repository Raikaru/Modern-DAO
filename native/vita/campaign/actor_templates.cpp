#include "actor_templates.h"
#include "inventory_io.h"
#include "world/area.h"
#include "Game/ScriptConstants.h"

#include <set>

namespace dao::vita::campaign {
namespace {
using binary::require;
using placement::localId;
constexpr unsigned magic = 0x31545644; // DVT1

// A template has no live orders, tactics, or references to other objects.
// Require its complete membership and identity before asking the session
// to reserve a single ID, even if the save will replace some of the rows.
void validate(const world::Area &area, const Inventory &source)
{
    require(source.module == 0 && source.area == 1 && source.party == 2);
    const auto &party = source.holders.at(source.party);
    require(party.backpack.empty() && party.plot.empty() && source.holders.size() <= 32768);
    unsigned count = 0;
    for (unsigned i = 0; i < area.objects.size(); ++i) {
        const auto &object = area.objects[i];
        if (object.type != world::Type::creature) continue;
        ++count;
        const auto id = localId(i);
        const auto *behavior = area.behavior(i);
        require(behavior && source.holders.count(id) && source.templateActors.count(id));
        const auto &holder = source.holders.at(id);
        const auto &actor = source.templateActors.at(id);
        require(holder.type == ScriptConst::OBJECT_TYPE_CREATURE && holder.shared == ~0u &&
                !holder.orders && !holder.tactics && holder.eventScript &&
                *holder.eventScript == area.text(object.script) &&
                holder.templateWeaponsDrawn && holder.packageAI && holder.rank &&
                holder.combatantType && holder.plotObject && holder.classRanks);
        if (behavior->rank != world::unknown) require(*holder.rank == int(behavior->rank));
        if (behavior->packageAI != world::unknown) require(*holder.packageAI == int(behavior->packageAI));
        if (behavior->combatant != world::unknown) require(*holder.combatantType == int(behavior->combatant));
        require(actor.id == id && actor.resource == area.text(object.resource) &&
                world::resourceName(actor.resource) && actor.appearance == object.appearance &&
                actor.abilities.size() <= 4096 && actor.immortal && actor.team &&
                actor.stealth && unsigned(*actor.stealth) <= 255 && unsigned(actor.gender) <= 255);
        if (behavior->race != world::unknown) require(actor.race == int(behavior->race));
        if (behavior->team != world::unknown) require(*actor.team == int(behavior->team));
        if (behavior->stealth != world::unknown) require(*actor.stealth == int(behavior->stealth));
    }
    require(source.holders.size() == count+1 && source.templateActors.size() == count);
    require(source.items.size() <= 65536);
    unsigned itemId = localId(unsigned(area.objects.size()));
    for (const auto &[id,item] : source.items)
        require(id == itemId++ && world::resourceName(item.resource) && item.stack > 0);
}
} // namespace

Inventory placement::emptyInventory()
{
    Inventory source;
    source.module = 0;
    source.area = 1;
    source.party = 2;
    source.holders[2].type = ScriptConst::OBJECT_TYPE_PARTY;
    return source;
}

binary::Bytes placement::encode(const world::Area &area, const Inventory &source)
{
    area.validate();
    validate(area,source);
    binary::Writer out;
    out.number(magic);
    out.number(0); // reserved
    out.write(area.text(area.objects.front().resource));
    out.count(area.objects);
    binary::putInventory(out,source);
    out.count(source.templateActors);
    for (const auto &[id,actor] : source.templateActors) {
        const unsigned index = id-localId(0);
        out.number(index);
        out.number(area.objects.at(index).record);
        out.write(actor.resource);
        out.number(*actor.appearance);
        out.number(actor.gender);
        out.number(actor.race);
        out.number(*actor.team);
        out.number(*actor.immortal);
        out.number(*actor.stealth);
        out.count(actor.abilities);
        for (auto ability : actor.abilities) out.number(ability);
    }
    require(out.bytes.size() <= binary::maximumSize);
    return std::move(out.bytes);
}

Inventory templateInventory(const binary::Bytes &bytes, const world::Area &area,
                            unsigned module, unsigned areaId, unsigned partyId,
                            const std::function<unsigned(unsigned)> &objectId,
                            const std::function<unsigned()> &allocate)
{
    require(bytes.size() <= binary::maximumSize && objectId && allocate);
    area.validate();
    binary::Reader in{bytes};
    require(in.number() == magic && in.number() == 0);
    require(in.text() == area.text(area.objects.front().resource) && in.number() == area.objects.size());
    auto source = binary::getInventory(in,0,1);
    for (auto n = in.count(32767); n; --n) {
        const auto i = in.count(unsigned(area.objects.size()-1));
        const auto &object = area.objects[i];
        require(object.type == world::Type::creature && in.number() == object.record);
        const auto id = localId(i);
        auto [it,fresh] = source.templateActors.try_emplace(id);
        require(fresh);
        auto &actor = it->second;
        actor.id = id;
        actor.resource = in.text();
        actor.appearance = in.number();
        actor.gender = int(in.count(255));
        actor.race = int(in.number());
        actor.team = int(in.number());
        actor.immortal = in.count(1) != 0;
        actor.stealth = int(in.count(255));
        for (auto k = in.count(4096); k; --k) actor.abilities.push_back(int(in.number()));
    }
    require(in.pos == bytes.size());
    validate(area,source);

    Inventory live;
    live.module = module;
    live.area = areaId;
    live.party = partyId;
    live.holders[partyId].type = ScriptConst::OBJECT_TYPE_PARTY;
    std::set<unsigned> reserved{module,areaId,partyId,~0u};
    require(reserved.size() == 4);
    std::vector<std::pair<unsigned,unsigned>> selected;
    for (const auto &row : source.templateActors) {
        const auto index = row.first-localId(0);
        const auto id = objectId(index);
        if (id == ~0u) continue;
        require(reserved.insert(id).second);
        selected.emplace_back(index,id);
    }
    auto bind = [&](unsigned &ref) {
        const auto id = allocate();
        require(reserved.insert(id).second);
        auto &item = source.items.at(ref);
        item.id = ref = id;
        live.items.emplace(id,std::move(item));
    };
    for (auto [index,id] : selected) {
        const auto &object = area.objects[index];
        const auto key = localId(index);
        auto &holder = source.holders.at(key);
        for (auto &item : holder.equipped) bind(item.id);
        for (auto &item : holder.backpack) bind(item);
        for (auto &item : holder.plot) bind(item);
        holder.orders.emplace().subactions.emplace();
        holder.tactics.emplace();
        live.holders.emplace(id,std::move(holder));
        auto &actor = source.templateActors.at(key);
        actor.id = id;
        actor.tag = area.text(object.tag);
        actor.conversation = area.text(area.behavior(index)->conversation);
        actor.position = {object.feet.x,object.feet.y,object.feet.z};
        actor.active = object.active != 0;
        actor.canLevelUp = false;
        actor.autoLevel = 0; // CreatureAbilities constructor
        actor.activeModals.emplace();
        live.templateActors.emplace(id,std::move(actor));
    }
    live.validate();
    return live;
}
} // namespace dao::vita::campaign
