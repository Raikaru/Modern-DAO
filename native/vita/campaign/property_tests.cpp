#include "properties.h"
#include "party.h"
#include "teams.h"
#include "worksheets.h"
#include "Game/ScriptConstants.h"
#include "Scripting/VMOpcodes.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace {
using namespace dao::vita::campaign;
using namespace ScriptConst;

void check(bool ok)
{
    if (!ok) throw std::runtime_error("Creature property test failed");
}
template<class F> void rejected(F work)
{
    try { work(); }
    catch (const std::exception &) { return; }
    throw std::runtime_error("Expected invalid creature metadata to fail");
}

void propertyTest()
{
    PropertyState state(std::vector<PropertyDefinition>{
        {1,1,0,0,100}, {2,1,0,0,100}, {3,1,0,0,100}, {4,1,0,0,100}, {5,1,0,0,100}, {6,1,0,0,100},
        {7,3,6,1,999}, {8,3,7,0,999}, {9,1,1,0,1000}, {10,1,2,0,1000}, {11,1,3,0,1000},
        {13,1,5,0,1000}, {15,2,0,1,25}, {32,1,8,-100,100}, {33,1,9,-100,100}, {53,1,4,-100,100},
        {1001,2,0,-100,100}, {2001,2,0,-100,100}});
    Snapshot save;
    auto &hero = save.party.emplace_back();
    hero.id = 60;
    using List = SavedStat::List;
    hero.saved = {{List::ordinary,1,14,1}, {List::ordinary,2,17}, {List::ordinary,3,9},
                  {List::ordinary,4,12}, {List::ordinary,5,17}, {List::ordinary,6,18},
                  {List::ordinary,7,100,5,120}, {List::ordinary,8,50,0,23},
                  {List::ordinary,15,17}, {List::heroic,1,12}, {List::party,1,13}};
    Actor other;
    other.id = 61;
    other.saved = {{List::heroic,1,20}, {List::party,1,42}};
    save.party.push_back(other);
    AreaContext context;
    bindParty(context, save);
    std::vector<PropertyChange> changes;
    auto get = [&](int id, int mode = PROPERTY_VALUE_TOTAL, unsigned actor = 60) {
        return state.get(context, changes, actor, id, mode);
    };
    check(state.type(1) == PROPERTY_TYPE_ATTRIBUTE && state.type(7) == PROPERTY_TYPE_DEPLETABLE &&
          state.type(15) == PROPERTY_TYPE_SIMPLE && state.type(500) == PROPERTY_TYPE_INVALID);
    check(get(7) == 145 && get(7,3) == 120 && get(8) == 50 && get(9) == 6 && get(10) == 7);
    check(get(11) == 0 && get(13) == 2 && get(32) == 4 && get(33) == 10 && get(53) == 1);
    check(get(15,3) == -1 && get(1001) == 12 && get(1001,1,61) == 20 && get(2001,1,61) == 13);
    check(get(500) == 0 && get(7,0) == -1);
    state.write(context, changes, 60, 15, 3, 10, false); // simple ignores current
    state.write(context, changes, 60, 15, 2, 10, true);  // UPDATE only adds modifier/current
    check(changes.empty());
    state.write(context, changes, 60, 15, 1, 50, false);
    check(get(15) == 25 && get(15,2) == 50);
    state.write(context, changes, 60, 6, 4, -7, true);
    check(get(7) == 110 && get(7,3) == 120);
    state.write(context, changes, 60, 7, 4, 0, false);
    check(get(7) == 105 && get(7,3) == 105);
    rejected([&] { state.write(context, changes, 60, 7, 3, -110, true); });
    state.write(context, changes, 60, 7, 3, -110, true, true);
    check(get(7,3) == 1);
    state.write(context, changes, 60, 7, 3, -110, true, false);
    check(get(7,3) == 0);
    state.write(context, changes, 61, 2001, 2, 9, false);
    check(get(2001) == 9 && state.get(context, {}, 60, 2001, 1) == 13);
    state.apply(changes);
    changes.clear();
    check(get(2001) == 9 && get(2001,1,61) == 9 && get(7,3) == 0 && get(7) == 105);
    rejected([&] { state.write(context, changes, 60, 1, 2, std::numeric_limits<float>::infinity(), false); });
    rejected([] { PropertyState reversed(std::vector<PropertyDefinition>{{1,1,0,32,9}}); });
    context.property = [](unsigned id, int property, int mode) {
        check(id == 62 && property == 7 && mode == 3);
        return 35.f;
    };
    check(get(7,3,62) == 35);
}

void templateTest()
{
    PropertyState properties(std::vector<PropertyDefinition>{
        {1,1,0,-5,35}, {2,1,0,10,35}, {3,1,0,-20,-3}, {6,1,0,8,32},
        {7,3,6,2,999}, {8,3,0,0,50}, {1001,2,0,0,20}, {2001,2,0,0,20}});
    AreaContext c;
    c.hero = 14;
    std::vector<PropertyChange> pending;
    auto get = [&](int id, int mode) { return properties.get(c,pending,14,id,mode); };
    rejected([&] { properties.useTemplate(~0u); });
    rejected([&] { get(7,PROPERTY_VALUE_CURRENT); });
    properties.useTemplate(14);
    check(get(1,PROPERTY_VALUE_BASE)==0 && get(2,PROPERTY_VALUE_BASE)==10 &&
          get(3,PROPERTY_VALUE_BASE)==-3 && get(7,PROPERTY_VALUE_CURRENT)==2 &&
          get(8,PROPERTY_VALUE_CURRENT)==0 && get(7,PROPERTY_VALUE_MODIFIER)==0);
    rejected([&] { get(1001,PROPERTY_VALUE_BASE); });
    rejected([&] { get(2001,PROPERTY_VALUE_BASE); });
    Actor saved;
    saved.id=14;
    c.savedActor=[&](unsigned id) { return id==14 ? &saved : nullptr; };
    c.property=[](unsigned,int,int) { return 91.f; };
    check(get(7,PROPERTY_VALUE_CURRENT)==2);
    Actor recruit;
    recruit.id=15;
    properties.useTemplate(recruit.id);
    c.savedActor=[&](unsigned id) { return id==14 ? &saved : id==15 ? &recruit : nullptr; };
    check(properties.get(c,{},15,1001,PROPERTY_VALUE_BASE)==91);
    std::vector<PoolMember> pool(1);
    pool.front().id=15;
    c.pool=&pool;
    check(properties.get(c,{},15,1001,PROPERTY_VALUE_BASE)==0 &&
          properties.get(c,{},15,1001,PROPERTY_VALUE_TOTAL)==0 &&
          properties.get(c,{},15,2001,PROPERTY_VALUE_BASE)==0);
    properties.write(c,pending,15,1001,PROPERTY_VALUE_BASE,7,false);
    properties.write(c,pending,15,2001,PROPERTY_VALUE_BASE,9,false);
    check(properties.get(c,pending,15,1001,PROPERTY_VALUE_BASE)==7 &&
          get(1001,PROPERTY_VALUE_BASE)==0 && get(2001,PROPERTY_VALUE_BASE)==9);
    pending.clear();
    recruit.properties.push_back({1001,91,0,-1,91});
    check(properties.get(c,{},15,1001,PROPERTY_VALUE_BASE)==91);
    recruit.saved.push_back({SavedStat::List::heroic,1,8,{},{}});
    check(properties.get(c,{},15,1001,PROPERTY_VALUE_BASE)==8);
    saved.saved.push_back({SavedStat::List::ordinary,7,40,0,33});
    check(get(7,PROPERTY_VALUE_CURRENT)==33);
    properties.write(c,pending,14,7,PROPERTY_VALUE_CURRENT,25,false);
    check(get(7,PROPERTY_VALUE_CURRENT)==25 && properties.get(c,{},14,7,PROPERTY_VALUE_CURRENT)==33);
    properties.apply(pending);
    pending.clear();
    properties.useTemplate(14);
    check(get(7,PROPERTY_VALUE_CURRENT)==25);
}

void teamTest()
{
    Teams area;
    area.add(50, OBJECT_TYPE_CREATURE, 2);
    area.add(51, OBJECT_TYPE_PLACEABLE, 2);
    area.add(52, OBJECT_TYPE_CREATURE, 2);
    area.add(53, OBJECT_TYPE_CREATURE, -1);
    std::vector<TeamMember> changes;
    area.assign(60, 2, changes); // outside area
    check(changes.empty());
    area.assign(53, 2, changes);
    area.assign(50, 3, changes);
    area.assign(50, 2, changes);
    check(area.get(53) == -1 && area.get(53, changes) == 2);
    check(area.members(2, OBJECT_TYPE_CREATURE, changes) == std::vector<unsigned>({52,53,50}));
    check(area.members(2, OBJECT_TYPE_PLACEABLE, changes) == std::vector<unsigned>{51});
    area.apply(changes);
    area.remove(53);
    check(area.members(2, OBJECT_TYPE_CREATURE) == std::vector<unsigned>({52,50}));
    check(area.members(-1, OBJECT_TYPE_CREATURE).empty());
}

void dispatchTest()
{
    namespace op = Scripting::VMOpcode;
    namespace tag = Scripting::ScriptType;
    std::vector<std::uint8_t> code{'N','C','S',' ','V','1','.','0','B',0,0,0,0};
    auto command = [&](int id, std::uint8_t n) {
        code.insert(code.end(), {op::Action,0,std::uint8_t(id>>8),std::uint8_t(id),n});
    };
    auto integer = [&](std::uint8_t n) { code.insert(code.end(), {op::Const,tag::Int,0,0,0,n}); };
    auto hero = [&] { command(502,0); };
    auto save = [&](std::uint8_t name) {
        code.insert(code.end(), {op::Const,tag::String,0,1,name,op::Const,tag::Object,0,0,0,0});
        command(64,3);
    };
    integer(2); integer(21); command(48,1); integer(1); hero(); command(740,4);
    integer(4); integer(5); command(48,1); integer(1); hero(); command(741,4);
    integer(1); integer(1); hero(); command(248,3); save('a');
    integer(1); hero(); command(739,2); save('b');
    integer(44); hero(); command(806,2);
    hero(); command(807,1); save('c');
    integer(44); command(808,1); command(708,1); save('d');
    code.insert(code.end(), {op::Return,0});
    check(code.size() < 256);
    code[12] = std::uint8_t(code.size());
    Scripts scripts;
    scripts.add("property", std::move(code));
    Snapshot snapshot;
    auto &member = snapshot.party.emplace_back();
    member.id = 60;
    member.saved = {{SavedStat::List::ordinary,1,5,2}};
    AreaContext context;
    bindParty(context, snapshot);
    context.owner.id = 77;
    context.handler = "property";
    PropertyState stats(std::vector<PropertyDefinition>{{1,1,0,0,50}});
    Teams teams;
    teams.add(60, OBJECT_TYPE_CREATURE, 1);
    teams.add(61, OBJECT_TYPE_CREATURE, 44);
    context.teams = &teams;
    rejected([&] { scripts.dispatch(context, {}); });
    context.statistics = &stats;
    auto out = scripts.dispatch(context, {});
    check(out.locals.size() == 4 && out.locals[0].value == 28 && out.locals[1].value == PROPERTY_TYPE_ATTRIBUTE &&
          out.locals[2].value == 44 && out.locals[3].value == 2);
    check(out.propertyChanges.size() == 2 && out.teamChanges.size() == 1);
    check(stats.get(context, {}, 60, 1, 1) == 7 && teams.get(60) == 1);
    stats.apply(out.propertyChanges);
    teams.apply(out.teamChanges);
    check(stats.get(context, {}, 60, 1, 1) == 28 && teams.get(60) == 44);
}

void installed(const char *rules, const char *actors)
{
    std::ifstream file(actors, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    check(size > 0 && size <= 64*1024*1024);
    file.seekg(0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    check(bool(file.read(reinterpret_cast<char *>(bytes.data()), size)));
    const Replay replay = Replay::decode(bytes);
    const Worksheets tables(rules);
    const PropertyState ruleset(tables);
    unsigned actorsTested{}, checks{}, comparisons{}, digest{2166136261u};
    for (auto &save : replay.saves) {
        AreaContext context;
        bindParty(context, save);
        for (auto &actor : save.party) {
            if (actor.saved.empty()) continue;
            ++actorsTested;
            for (int table : {0x62, 0x10d, 0x10e}) for (int id : tables.rowIds(table)) {
                check(ruleset.type(id) > 0);
                for (int mode : {1,2,3,4}) {
                    const float value = ruleset.get(context, {}, actor.id, id, mode);
                    unsigned word;
                    std::memcpy(&word, &value, sizeof(word));
                    digest = (digest ^ word) * 16777619u;
                    ++checks;
                }
            }
            // Compare against the independent, unlinked collector values.
            for (const Property &p : actor.properties) {
                check(ruleset.get(context, {}, actor.id, p.id, 1) == p.total);
                check(ruleset.get(context, {}, actor.id, p.id, 2) == p.base);
                check(ruleset.get(context, {}, actor.id, p.id, 3) == p.current);
                check(ruleset.get(context, {}, actor.id, p.id, 4) == p.modifier);
                comparisons += 4;
            }
        }
    }
    std::printf("property_actors=%u reads=%u compared=%u check=%08x\n",
                actorsTested, checks, comparisons, digest);
    if (actorsTested) check(checks > 0 && comparisons > 0);
}
} // namespace

int main(int argc, char **argv) try
{
    propertyTest();
    templateTest();
    teamTest();
    dispatchTest();
    if (argc == 3) installed(argv[1], argv[2]);
    else check(argc == 1);
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
