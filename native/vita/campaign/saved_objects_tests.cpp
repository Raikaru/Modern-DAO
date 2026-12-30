#include "saved_objects.h"
#include "talk.h"
#include "replay_scene.h"
#include "worksheets.h"
#include "Scripting/VMOpcodes.h"

#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::campaign;
using dao::vita::campaign::replay::check;

template<class F> void reject(F f)
{
    try { f(); } catch (const std::exception &) { return; }
    throw std::runtime_error("Malformed saved objects were accepted");
}

void partyRoundTrip()
{
    namespace op = Scripting::VMOpcode;
    namespace tag = Scripting::ScriptType;
    world::Bytes permit{'N','C','S',' ','V','1','.','0','B',0,0,0,32,
        op::Const,tag::Int,0,0,0,1,op::Const,tag::Object,0,0,0,0,op::Action,0,3,45,2,op::Return,0};
    Replay pack;
    pack.catalog.scripts.try_emplace(1,"allow",std::move(permit));
    auto &save = pack.saves.emplace_back();
    save.moduleId = 1;
    save.areaId = 2;
    save.partyId = 3;
    save.autoLevelDefault = 1;
    save.seenLines.emplace();
    save.area = "gate";
    save.pool.emplace().push_back({{8,"hero"},1,true});
    auto &hero = save.party.emplace_back();
    hero.id = 8;
    hero.race = 1;
    hero.active = true;
    hero.activeModals.emplace();
    hero.immortal = false;
    hero.team = -1;
    hero.canLevelUp = false;
    hero.appearance = 0;
    hero.autoLevel = -1;
    const auto bytes = pack.encode();
    const auto restored = Replay::decode(bytes);
    const auto &snapshot = restored.saves.front();
    const auto &actor = snapshot.party.front();
    check(restored.encode() == bytes && snapshot.autoLevelDefault == 1 &&
          snapshot.moduleId == 1 && snapshot.areaId == 2 && snapshot.partyId == 3 &&
          actor.immortal == false && actor.team == -1 && actor.canLevelUp == false &&
          actor.appearance == 0 && actor.autoLevel == -1, "Party snapshot round trip");
    save.moduleId = save.areaId;
    reject([&] { Replay::decode(pack.encode()); });
    save.moduleId = hero.id;
    reject([&] { Replay::decode(pack.encode()); });
}

void synthetic(const std::string &path)
{
    SavedObjects initial;
    initial.module = 2;
    initial.area = 3;
    initial.areaTag = "gate";
    initial.primary = "map";
    initial.gui = 9;
    initial.lastPin = 2;
    auto &map = initial.maps.emplace_back();
    map.id = 4;
    map.tag = "map";
    map.playerArea = "gate";
    map.before = {{0.5f, 1.25f}};
    map.after = {{0.75f, 1.5f}};
    map.pins = {{{6,"near"}, 2, 1, true, true, 20}, {{5,"far"}, 0, -1, false, false, 22}};
    auto &o = initial.objects.emplace_back();
    o.id = 7;
    o.type = ScriptConst::OBJECT_TYPE_CREATURE;
    o.tag = "guard";
    o.resource = "officer";
    o.position = world::Point{2,3,4};
    o.orientation = std::array<float,4>{0,0,0,1};
    o.team = -1;
    o.active = false;
    o.immortal = false;
    o.health = 0.f;
    auto &actor = initial.actors[o.id];
    actor.id = o.id;
    actor.team = -1;
    actor.immortal = false;
    actor.stealth = 0;
    actor.appearance = 0;
    actor.autoLevel = 2;
    actor.canLevelUp = false;
    actor.saved = {{SavedStat::List::ordinary, 7, 12.f, 2.f, 0.f}};
    actor.activeModals.emplace().push_back(5);
    initial.locals[o.id].integers["seen"] = 8;
    initial.locals[o.id].objects["owner"] = 2;
    initial.locals[o.id].strings["name"] = "a\xc3\xa9";
    auto other = initial;
    other.objects.front().active = true;
    auto &gear = other.inventory.emplace();
    gear.module = other.module;
    gear.area = other.area;
    gear.party = 30;
    gear.holders[30].type = ScriptConst::OBJECT_TYPE_PARTY;
    gear.holders[7] = {ScriptConst::OBJECT_TYPE_CREATURE, ~0u, 0, {{31,0,0}}};
    auto &sword = gear.items[31];
    sword.id = 31;
    sword.tag = "blade";
    sword.resource = "test";
    const auto packed = SavedObjects::encode({initial,other});
    bool ownFile = false;
    auto write = [&](const auto &bytes) {
        if (ownFile) check(std::remove(path.c_str()) == 0, "Cannot replace generated test file");
        auto *file = std::fopen(path.c_str(), "wbx");
        check(file, "Cannot create a new test file");
        ownFile = true;
        const auto written = std::fwrite(bytes.data(), 1, bytes.size(), file);
        check(!std::fclose(file) && written == bytes.size(), "Could not write test file");
    };
    write(packed);
    auto first = SavedObjects::read(path, 0);
    auto second = SavedObjects::read(path, 1);
    reject([&] { SavedObjects::read(path, 2); });
    check(SavedObjects::encode({first,second}) == packed &&
          !first.inventory && second.inventory && second.inventory->equipped(7,0) == 31 &&
          first.objects.at(0).active == false && second.objects.at(0).active == true &&
          !first.objects.at(0).plot && first.objects.at(0).immortal == false &&
          first.findActor(7)->appearance == 0 && first.findActor(7)->autoLevel == 2 &&
          first.findActor(7)->canLevelUp == false && first.findActor(7)->activeModals->at(0) == 5,
          "Saved object round trip");
    Locals locals;
    locals.integers = {{"seen",1},{"default",2}};
    first.overlayLocals(7,locals);
    check(locals.integers.at("seen") == 8 && locals.integers.at("default") == 2 &&
          locals.objects.at("owner") == 2 && locals.strings.at("name") == "a\xc3\xa9", "Local override");

    Module module;
    auto &registered = module.maps.emplace_back();
    registered.tag = "map";
    registered.pins = {{"far","camp",""},{"near","gate",""}};
    NamedObjects index;
    index.add("gate", 3);
    auto restored = first.restoreTravel(module,index);
    check(index.find("map") == 4 && index.find("near") == 6 && restored.primary == 4 &&
          restored.locations.at(6).state == 2 && restored.locations.at(5).lastState == -1 &&
          restored.maps.at(4).player == 6 && restored.gui == 9, "Map restore");
    registered.pins[1].tag = "other";
    NamedObjects empty;
    reject([&] { first.restoreTravel(module,empty); });
    check(empty.find("map") == ~0u, "Partially registered invalid map");
    world::Area area;
    auto add = [&](std::string_view name) {
        unsigned offset = unsigned(area.strings.size());
        area.strings.insert(area.strings.end(),name.begin(),name.end());
        area.strings.push_back(0);
        return offset;
    };
    area.objects.emplace_back().tag = add("gate");
    world::Object target;
    target.type = world::Type::creature;
    target.tag = add("guard");
    target.resource = add("officer");
    area.objects.push_back(target);
    check(first.match(area).at(1) == 0, "Unique moved instance");
    area.objects.push_back(target);
    check(first.match(area) == std::vector<unsigned>({~0u,~0u,~0u}), "Ambiguous moved instance");
    area.objects[2].feet = *o.position;
    check(first.match(area) == std::vector<unsigned>({~0u,~0u,0}), "Coincident instance");
    first.applyPlacements(area, first.match(area));
    check(area.objects[1].active == 1 && area.objects[2].active == 0, "Restored activity");
    reject([&] { first.applyPlacements(area,{~0u,0,0}); });
    auto damaged = packed;
    damaged.pop_back();
    write(damaged);
    reject([&] { SavedObjects::read(path,0); });
    damaged = packed;
    damaged.back() = 1; // invalid item flags in the second slot only
    write(damaged);
    check(!SavedObjects::read(path,0).inventory, "Unexpected item trailer");
    reject([&] { SavedObjects::read(path,1); });
    damaged = packed;
    damaged[8] = 0;
    write(damaged);
    reject([&] { SavedObjects::read(path,0); });
    other.objects.front().id = other.module;
    other.actors.clear();
    write(SavedObjects::encode({other}));
    reject([&] { SavedObjects::read(path,0); });

    ActiveEffects effects;
    effects.module = 2;
    effects.area = 3;
    effects.nextId = 56;
    auto &e = effects.byOwner[7].emplace_back();
    e.id = 54;
    e.creator = 8;
    e.type = 23;
    e.integers = {-4,7};
    e.objects = {0,8,~0u};
    e.floats = {-0.25f,0.f};
    e.strings = {"a\xc3\xa9",""};
    auto effectPack = ActiveEffects::encode({effects});
    write(effectPack);
    const auto status = ActiveEffects::read(path,0);
    check(ActiveEffects::encode({status}) == effectPack &&
          status.byOwner.at(7).at(0).floats == e.floats &&
          !status.byOwner.at(7).at(0).engine &&
          status.byOwner.at(7).at(0).strings == e.strings,
          "Effect data round trip");
    reject([&] { SavedObjects::read(path,0); });
    auto params = std::make_shared<EffectEngineData>();
    params->flags = {1,0,0,1};
    params->integers = {-1,2,3};
    params->floats = {0.5f,2.f};
    e.engine = params;
    auto extendedPack = ActiveEffects::encode({effects});
    write(extendedPack);
    const auto extended = ActiveEffects::read(path,0);
    auto values = extended.byOwner.at(7).at(0).engine;
    check(values && values->flag(3) && !values->flag(4) && values->integers == params->integers &&
          values->floats == params->floats && ActiveEffects::encode({extended}) == extendedPack,
          "Engine effect data round trip");
    extendedPack.pop_back();
    write(extendedPack);
    reject([&] { ActiveEffects::read(path,0); });
    e.floats[0] = std::numeric_limits<float>::infinity();
    write(ActiveEffects::encode({effects}));
    reject([&] { ActiveEffects::read(path,0); });
    e.floats.clear();
    e.strings = {std::string("a\0b",3)};
    write(ActiveEffects::encode({effects}));
    reject([&] { ActiveEffects::read(path,0); });
    check(std::remove(path.c_str()) == 0, "Object test cleanup");
}

void installed(const char *pack, const char *party, const char *dvm, const char *dva, const char *areas,
               const TalkTables &text, const char *effects, const Worksheets *tables)
{
    const auto actors = Replay::decode(replay::read(party));
    const auto module = Module::decode(replay::read(dvm));
    const auto rules = Interactions::decode(replay::read(dva));
    replay::Index index;
    for (const auto &name : rules.areas) index.add(world::Area::read(areas, name));
    unsigned maps{}, pins{}, saved{}, assigned{}, loaded{}, stats{}, health{}, hidden{}, localSets{}, partyMatches{};
    unsigned digest{2166136261u};
    unsigned holders{}, items{}, worn{}, itemDigest{2166136261u};
    unsigned literal{}, named{}, references{};
    unsigned creatures{}, actorLiterals{}, actorIds{}, actorLabels{};
    unsigned current{}, pending{}, stages{}, executing{}, linked{}, marked{}, engineCount{};
    unsigned appearances{}, stained{}, tactics{}, enabled{}, entries{}, posture{}, drawn{};
    unsigned withPrice{}, withGroup{}, plain{}, repriced{}, equalCost{};
    auto feed = [&](unsigned n) { itemDigest = (itemDigest ^ n) * 16777619u; };
    auto mix = [&](unsigned n) { digest = (digest ^ n) * 16777619u; };
    for (unsigned i = 0; i < actors.saves.size(); ++i) {
        const auto &snapshot = actors.saves[i];
        const auto state = SavedObjects::read(pack, i);
        std::optional<ActiveEffects> restoredEffects;
        if (effects) {
            restoredEffects = ActiveEffects::read(effects,i);
            check(restoredEffects->module == state.module && restoredEffects->area == state.area,
                  "Mismatched saved effects");
            for (const auto &[owner,list] : restoredEffects->byOwner)
                for (const auto &effect : list) engineCount += bool(effect.engine);
        }
        if (state.inventory) {
            const auto &inventory = *state.inventory;
            check(snapshot.partyId == inventory.party, "Mismatched party inventory");
            inventory.validateParty(snapshot);
            feed(inventory.party);
            holders += unsigned(inventory.holders.size());
            items += unsigned(inventory.items.size());
            for (const auto &[id,item] : inventory.items) {
                withPrice += bool(item.price);
                withGroup += bool(item.grouping);
                if (item.traits && item.traits->hasRunes == false) {
                    ++plain;
                    if (tables && item.price && item.grouping) {
                        ++repriced;
                        equalCost += item.calculateCost(*tables,item.material) == item.price->current;
                    }
                }
                if (!item.nameOverride.empty()) ++literal;
                else if (item.nameId != ~0u) {
                    ++references;
                    if (text.count()) {
                        const auto label = text.find(item.nameId);
                        if (label && !label->empty()) ++named;
                    }
                }
            }
            for (const auto &[id,row] : inventory.holders) {
                if (row.type == ScriptConst::OBJECT_TYPE_CREATURE) {
                    ++creatures;
                    appearances += bool(row.gore);
                    stained += row.gore.value_or(0.f) > 0;
                    posture += bool(row.templateWeaponsDrawn);
                    drawn += row.templateWeaponsDrawn.value_or(false);
                    if (row.tactics) {
                        ++tactics;
                        enabled += row.tactics->enabled;
                        entries += unsigned(row.tactics->entries.size());
                    }
                    if (row.orders) {
                        current += bool(row.orders->current);
                        pending += unsigned(row.orders->pending.size());
                        if (row.orders->subactions) for (const auto &step : *row.orders->subactions) {
                            ++stages;
                            if (step.type != 51) continue;
                            ++executing;
                            const auto *top = restoredEffects ? restoredEffects->topAnimation(id) : nullptr;
                            if (!top || step.integers.empty() || step.integers[0] != top->type) continue;
                            const int threshold = step.integers.size() > 2 ? step.integers[2] : 0;
                            if (top->animationPriority < threshold) continue;
                            ++linked;
                            if (top->engine && top->durationType == ScriptConst::EFFECT_DURATION_TYPE_DEATH)
                                marked += top->engine->flag(3);
                        }
                    }
                    if (!row.nameOverride.empty()) ++actorLiterals;
                    else if (row.nameId != ~0u) {
                        ++actorIds;
                        if (text.count()) {
                            const auto label = text.find(row.nameId);
                            if (label && !label->empty()) ++actorLabels;
                        }
                    }
                }
                feed(id);
                feed(row.activeSet);
                if (row.shared != ~0u) check(snapshot.findActor(id), "Unknown shared inventory actor");
                worn += unsigned(row.equipped.size());
                auto add = [&](unsigned key) {
                    const auto &item = inventory.items.at(key);
                    feed(key);
                    feed(unsigned(item.stack));
                    feed(unsigned(item.ability));
                    feed(unsigned(item.material));
                    feed(item.plot);
                    feed(item.damaged);
                    feed(item.droppable);
                    feed(item.indestructible);
                };
                for (auto e : row.equipped) {
                    feed(e.slot);
                    feed(e.set);
                    add(e.id);
                }
                for (auto key : row.backpack) add(key);
                for (auto key : row.plot) add(key);
            }
        }
        check(snapshot.moduleId == state.module && snapshot.areaId == state.area &&
              world::equal(snapshot.area,state.areaTag), "Snapshot ID mismatch");
        NamedObjects names;
        auto travel = state.restoreTravel(module,names);
        maps += unsigned(travel.maps.size());
        pins += unsigned(travel.locations.size());
        check(state.primary.empty() || travel.primary != ~0u, "Missing saved primary map");
        check(state.secondary.empty() || travel.secondary != ~0u, "Missing saved secondary map");
        for (const auto &[id,row] : travel.locations) {
            mix(id);
            mix(unsigned(row.state));
            mix(unsigned(row.lastState));
            mix(row.recent);
            mix(row.activatedOnce);
        }
        auto area = world::Area::read(areas, index.find(state.areaTag));
        const auto entries = state.match(area);
        const auto partyRows = state.partyPlacements(area, snapshot, entries);
        for (auto actor : partyRows) if (actor != ~0u) {
            check(snapshot.findActor(actor), "Missing party placement");
            ++partyMatches;
        }
        check(entries.size() == area.objects.size(), "Invalid restored placement count");
        state.applyPlacements(area,entries);
        area.validate();
        unsigned placements{}, characters{}, avatars{}, active{};
        std::set<unsigned> used;
        for (std::size_t slot = 0; slot < entries.size(); ++slot) {
            const auto j = entries[slot];
            if (j == ~0u) continue;
            check(used.insert(j).second, "Repeated saved ID");
            const auto &o = state.objects.at(j);
            if (o.active) check(area.objects[slot].active == *o.active, "Missing restored activity");
            ++placements;
            if (o.type == ScriptConst::OBJECT_TYPE_CREATURE) {
                ++characters;
                if (o.active.value_or(false)) ++active;
                const auto *actor = state.findActor(o.id);
                check(actor && actor->team == o.team && actor->immortal == o.immortal, "Missing actor metadata");
                if (o.health) ++health;
                if (!actor->saved.empty()) ++stats;
                if (o.active == false) ++hidden;
            }
            mix(o.id);
            mix(o.active ? unsigned(*o.active) : 2u);
            mix(o.type);
        }
        for (const auto &row : area.objects) avatars += row.type == world::Type::creature;
        for (const auto &o : state.objects) check(!snapshot.findActor(o.id), "Party actor ID collision");
        std::printf("snapshot=%u saved_objects=%zu assigned=%u authored=%zu npc_saved=%zu "
                    "npc_assigned=%u npc_authored=%u npc_active_assigned=%u\n",
                    i,state.objects.size(),placements,area.objects.size()-1,state.actors.size(),
                    characters,avatars,active);
        saved += unsigned(state.objects.size());
        assigned += placements;
        loaded += characters;
        localSets += unsigned(state.locals.size());
    }
    std::printf("saved=%u assigned=%u npc_assigned=%u npc_stats=%u npc_hp=%u npc_inactive=%u "
                "maps=%u pins=%u local_sets=%u check=%08x\n",
                saved,assigned,loaded,stats,health,hidden,maps,pins,localSets,digest);
    std::printf("party_placements=%u\n", partyMatches);
    if (holders) std::printf("inventory_holders=%u items=%u equipped=%u check=%08x\n",
                             holders,items,worn,itemDigest);
    if (holders) std::printf("literal_names=%u name_ids=%u resolved_names=%u tables=%zu\n",
                             literal,references,named,text.count());
    if (holders) std::printf("actors=%u literal_actor_names=%u actor_name_ids=%u resolved_actor_names=%u\n",
                             creatures,actorLiterals,actorIds,actorLabels);
    if (holders) std::printf("active_orders=%u pending=%u subactions=%u execute_effect=%u linked=%u "
                             "death_marked=%u engine_records=%u\n",
                             current,pending,stages,executing,linked,marked,engineCount);
    if (holders) std::printf("appearance_levels=%u nonzero=%u posture=%u drawn=%u tactics=%u enabled=%u entries=%u\n",
                             appearances,stained,posture,drawn,tactics,enabled,entries);
    if (holders) std::printf("priced_items=%u grouped_items=%u plain_items=%u recalculated=%u cost_matches=%u\n",
                             withPrice,withGroup,plain,repriced,equalCost);
    check(assigned && loaded, "No matched snapshots");
}
} // namespace

int main(int argc, char **argv) try
{
    if (argc == 2) {
        partyRoundTrip();
        synthetic(std::string(argv[1]) + "/generated-test.dvo");
    }
    else if (argc >= 6) {
        TalkTables text;
        int next = 6;
        const char *effects = nullptr;
        if (next+1 < argc && std::string_view(argv[next]) == "--effects") {
            effects = argv[next+1];
            next += 2;
        }
        std::optional<Worksheets> tables;
        if (next+1 < argc && std::string_view(argv[next]) == "--tables") {
            tables.emplace(argv[next+1]);
            next += 2;
        }
        for (int i=next; i<argc; ++i) text.add(argv[i]);
        installed(argv[1],argv[2],argv[3],argv[4],argv[5],text,effects,tables ? &*tables : nullptr);
    }
    else return 2;
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
