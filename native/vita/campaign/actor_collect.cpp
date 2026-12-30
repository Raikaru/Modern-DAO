#include "actor_templates.h"
#include "area.h"
#include "inventory_collect.h"
#include "world/area.h"

#include <cstdio>

namespace dao::vita::campaign {
namespace {
using File = convert::Gff3;
using Row = File::Record;
using saved::InventoryCollector;

void check(bool valid, const char *why)
{
    if (!valid) throw std::runtime_error(why);
}

int number(const Row &row, const char *key, int fallback = 0)
{
    auto found = row.find(key);
    if (found == row.end()) return fallback;
    const auto &field = found->second;
    switch (field.word(0)) {
    case 0: return field.get<std::uint8_t>(8);
    case 4: case 5: return int(field.word(8));
    default: throw std::runtime_error("Invalid actor template integer");
    }
}

std::string resource(const File &file,const Row &row)
{
    const auto &field = row.at("TemplateResRef");
    check(field.word(0) == 11,"Invalid placement template field");
    const std::size_t offset = field.word(8);
    auto ref = data::lower(file.values.ascii(offset+1,file.values.get<std::uint8_t>(offset)));
    check(world::resourceName(ref),"Invalid placement resource");
    return ref;
}

template<class Visit>
void entries(const File &file, const Row &row, const char *key, Visit visit)
{
    auto it = row.find(key);
    if (it == row.end()) return;
    check(it->second.word(0) == 15,"Invalid actor template list");
    const std::size_t start = it->second.word(8);
    if (start == ~0u) return;
    const auto count = file.lists.word(start);
    check(count <= 4096,"Actor template list too large");
    auto members = file.lists.sub(start+4,4*count);
    for (unsigned i = 0; i < count; ++i) {
        const auto id = members.word(4*i);
        const auto child = file.record(id);
        // The GFF structure's type is the equipment slot. Its index in
        // this list only determines insertion order.
        visit(file.records.word(std::size_t(id)*12),child);
    }
}

void abilities(Actor &actor,const File &file,const Row &row)
{
    const auto append = [&](const char *list, const char *field) {
        entries(file,row,list,[&](unsigned,const Row &value) {
            int id = number(value,field,-1);
            auto &known = actor.abilities;
            if (id != -1 && std::find(known.begin(),known.end(),id) == known.end()) known.push_back(id);
        });
    };
    append("SpellList","SpellNumber");
    append("TalentList","TalentNumber");
    append("SkillList","SkillID");
}

class Templates {
    const data::Installation &game;
    const Worksheets &rules;
    std::map<std::string,InventoryItem> items;

    InventoryItem definition(const std::string &name) const
    {
        check(game.contains(name+".uti"),"Missing placed equipment template");
        const auto bytes = game.read(name+".uti");
        File file(bytes,"UTI V3.2");
        auto row = file.record();
        auto item = InventoryCollector::templateItem(file,row);
        item.resource = name;
        if (auto it = row.find("Tag"); it != row.end()) item.tag = file.text(it->second);
        if (item.tag.empty()) item.tag = name;
        item.stack = number(row,"StackSize",1);
        item.maximum = int(rules.number(6,item.base,0x39974122).value_or(0));
        item.ability = number(row,"AbilityID");
        if (item.ability < 0) item.ability = 200000;
        item.material = number(row,"Material");
        item.plot = number(row,"Plot") != 0;
        item.traits->hasRunes = false;
        auto &group = item.grouping.emplace();
        std::map<int,int> powers;
        entries(file,row,"PropertiesList",[&](unsigned,const Row &field) {
            const auto key = number(field,"PropertyID",-1);
            const auto power = number(field,"PropertyPower",-1);
            if (key != -1 && power != -1) powers.emplace(key,power);
        });
        // CCItem adds the authored on-hit property after the regular
        // list. The first power for a duplicate ID takes precedence.
        const auto onHit = number(row,"OnHitEffectID",200000);
        const auto power = number(row,"OnHitPower");
        if (row.count("PropertiesList") && onHit != 200000 && power > 0) powers.emplace(onHit,power);
        group.properties.assign(powers.begin(),powers.end());
        item.price = InventoryItem::Price{number(row,"Cost"),0};
        item.price->current = item.calculateCost(rules,item.material);
        return item;
    }

    InventoryItem item(const File &file, const Row &row, unsigned id)
    {
        const auto name = resource(file,row);
        auto it = items.find(name);
        if (it == items.end()) it = items.emplace(name,definition(name)).first;
        auto value = it->second;
        value.id = id;
        value.stack = number(row,"StackSize",value.stack);
        value.droppable = number(row,"Droppable",value.droppable) != 0;
        value.traits->stealable = number(row,"Stealable",value.traits->stealable) != 0;
        value.grouping->infinite = number(row,"Infinite") != 0;
        return value;
    }

public:
    Templates(const data::Installation &game,const Worksheets &rules) : game(game), rules(rules) {}
    Inventory collect(const world::Area &area)
    {
        auto source = placement::emptyInventory();
        auto next = placement::localId(unsigned(area.objects.size()));
        const auto bytes = game.read(std::string(area.text(area.objects.front().resource))+".are");
        const File are(bytes,"ARE V3.2");
        for (unsigned i = 0; i < area.objects.size(); ++i) {
            const auto &object = area.objects[i];
            if (object.type != world::Type::creature) continue;
            const auto placed = are.record(object.record);
            const auto name = resource(are,placed);
            check(name == area.text(object.resource) && game.contains(name+".utc"),
                  "Missing or mismatched creature template");
            const auto data = game.read(name+".utc");
            const File utc(data,"UTC V3.2");
            auto row = utc.record();
            auto field = [&](const char *key,int fallback = 0) {
                return number(placed,key,number(row,key,fallback));
            };
            const auto id = placement::localId(i);
            auto &actor = source.templateActors[id];
            actor.id = id;
            actor.resource = name;
            actor.appearance = object.appearance;
            auto readGender = [&](const File &file, const Row &fields) {
                if (auto it = fields.find("Appearance Data"); it != fields.end()) {
                    check(it->second.word(0) == 14,"Invalid appearance structure");
                    actor.gender = number(file.record(it->second.word(8)),"Gender",actor.gender);
                }
            };
            readGender(utc,row);
            readGender(are,placed);
            actor.race = field("Race",-1);
            actor.team = field("TeamId",-1);
            actor.immortal = field("Immortal") != 0;
            actor.stealth = field("StealthMode");
            abilities(actor,utc,row);
            abilities(actor,are,placed);
            auto &holder = source.holders[id] = InventoryCollector::templateHolder(utc,row);
            holder.eventScript = area.text(object.script);
            holder.rank = field("Rank");
            holder.packageAI = field("PackageAI");
            holder.combatantType = field("Combatant",ScriptConst::CREATURE_TYPE_COMBATANT);
            holder.plotObject = field("Plot") != 0;
            holder.templateWeaponsDrawn = field("WeaponsDrawn") != 0;
            holder.classRanks.emplace();
            holder.gore = 0;
            holder.capacity = 0x60; // ListItemLocation constructor
            auto load = [&](const char *key,bool worn) {
                const bool override = placed.count(key) != 0;
                const auto &file = override ? are : utc;
                entries(file,override ? placed : row,key,[&](unsigned slot,const Row &entry) {
                    auto value = item(file,entry,next);
                    if (worn) {
                        const int set = number(entry,"SetNumber",-1);
                        holder.equipped.push_back({next,slot,set == -1 ? holder.activeSet : unsigned(set)});
                    } else (value.plot ? holder.plot : holder.backpack).push_back(next);
                    source.items.emplace(next,std::move(value));
                    ++next;
                });
            };
            load("Equip_ItemList",true);
            load("ItemList",false);
        }
        return source;
    }
};
} // namespace

int collectActors(int argc,char **argv)
{
    if (argc != 6) {
        std::fprintf(stderr,"Usage: dao_actor_collect GAME RULES_DVG AREAS OUTPUT_DVT AREA\n");
        return 2;
    }
    const data::Installation game(argv[1]);
    const Worksheets rules(argv[2]);
    const auto area = world::Area::read(argv[3],argv[5]);
    auto source = Templates(game,rules).collect(area);
    const auto bytes = placement::encode(area,source);
    unsigned next = placement::localId(unsigned(area.objects.size()));
    auto live = templateInventory(bytes,area,0,1,2,placement::localId,[&]{ return next++; });
    check(live.items.size() == source.items.size(),"Actor pack lost equipment");
    AreaContext context;
    context.templateInventory = &live;
    context.worksheets = &rules;
    unsigned ranged = 0, equipped = 0, abilities = 0;
    for (const auto &[id,actor] : live.templateActors) {
        auto setup = AttackSetup::load(context,id);
        ranged += setup.ranged;
        equipped += setup.mainHand != ~0u;
        abilities += unsigned(actor.abilities.size());
    }
    auto *file = std::fopen(argv[4],"wbx");
    check(file,"Cannot create new private actor pack");
    auto written = std::fwrite(bytes.data(),1,bytes.size(),file);
    check(!std::fclose(file) && written == bytes.size(),"Actor pack write failed");
    std::printf("actors=%zu items=%zu abilities=%u main_hand=%u ranged=%u bytes=%zu\n",
                live.templateActors.size(),live.items.size(),abilities,equipped,ranged,bytes.size());
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc,char **argv) try
{
    return dao::vita::campaign::collectActors(argc,argv);
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
