#include "campaign/interaction.h"
#include "campaign/catalog.h"
#include "campaign/module.h"
#include "campaign/plots.h"
#include "campaign/bank.h"
#include "campaign/worksheets.h"
#include "campaign/startup.h"
#include "campaign/party.h"
#include "campaign/stage.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
void check(bool value, const char *why)
{
    if (!value) throw std::runtime_error(why);
}
world::Bytes read(const char *path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    check(size > 0 && size <= (8 << 20), "Invalid pack size");
    world::Bytes bytes(static_cast<std::size_t>(size));
    check(bool(input.seekg(0).read(reinterpret_cast<char *>(bytes.data()), size)), "Incomplete pack");
    return bytes;
}
std::string key(std::string_view value)
{
    std::string text(value);
    for (char &c : text) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    return text;
}

struct Index {
    std::map<std::string, std::string> names;
    std::map<std::string, std::set<std::string>> waypoints;

    void add(const world::Area &area)
    {
        const auto &root = area.objects.front();
        const auto name = key(area.text(root.resource));
        auto alias = [&](const std::string &s) {
            if (s.empty()) return;
            auto [it, inserted] = names.emplace(s, name);
            if (!inserted && it->second != name) it->second.clear();
        };
        alias(name);
        alias(key(area.text(root.tag)));
        auto &points = waypoints[name];
        std::set<std::string> seen;
        for (const auto &object : area.objects) if (object.type == world::Type::waypoint) {
            auto tag = key(area.text(object.tag));
            if (seen.insert(tag).second) points.insert(tag);
            else points.erase(tag);
        }
    }
    std::string find(std::string_view tag) const
    {
        auto it = names.find(key(tag));
        return it == names.end() ? std::string{} : it->second;
    }
    bool resolves(const Transition &target) const
    {
        const auto name = find(target.area);
        return !name.empty() && !target.waypoint.empty() && waypoints.at(name).count(key(target.waypoint));
    }
};

AreaContext prepare(const Snapshot &save, const Index &index)
{
    AreaContext context;
    std::set<unsigned> used;
    bindParty(context, save);
    for (auto &member : context.party) used.insert(member.id);
    if (context.pool) for (auto &member : *context.pool) used.insert(member.id);
    unsigned next = 0;
    auto freeId = [&] {
        while (used.count(next)) ++next;
        return next++;
    };
    context.owner.id = freeId();
    context.area.id = freeId();
    context.module.id = freeId();
    context.module.type = ScriptConst::OBJECT_TYPE_MODULE;
    context.module.active = true;
    // CCModule checks area membership. Separately test waypoint resolution
    // before a caller would be allowed to move the player.
    context.canEnter = [&index](const Transition &t) { return !index.find(t.area).empty(); };
    context.random = {0}; // deterministic input, separate from the user's saved RNG state
    context.milliseconds = 0;
    return context;
}

// Registration order is deterministic. These live IDs are deliberately
// independent of ARE record indices and the actor IDs from the save.
struct ReplayScene {
    NamedObjects names;
    TravelState travel;
    std::set<unsigned> reserved;
    std::map<unsigned, ScriptObject> objects;
    unsigned next{};

    unsigned add(std::string_view tag, int type, bool active)
    {
        while (reserved.count(next)) ++next;
        const auto id = next++;
        auto &ref = objects[id];
        ref.id = id;
        ref.type = type;
        ref.active = active;
        ref.tag = tag;
        names.add(tag, id);
        return id;
    }
    void bind(const Module &module, AreaContext &context)
    {
        reserved = {context.area.id, context.module.id};
        for (auto &member : context.party) reserved.insert(member.id);
        if (context.pool) for (auto &member : *context.pool) reserved.insert(member.id);
        for (auto &map : module.maps) {
            const auto id = add(map.tag, ScriptConst::OBJECT_TYPE_MAP, true);
            std::vector<unsigned> pins;
            for (auto &pin : map.pins) pins.push_back(add(pin.tag, ScriptConst::OBJECT_TYPE_MAPPATCH, true));
            travel.add(map, id, pins);
        }
        if (context.area.id != ~0u) names.add(context.area.tag, context.area.id);
        if (context.pool) {
            for (auto &member : *context.pool) {
                names.add(member.tag, member.id);
                auto &entry = objects[member.id];
                entry.id = member.id;
                entry.tag = member.tag;
                entry.type = ScriptConst::OBJECT_TYPE_CREATURE;
                entry.active = member.active;
            }
        } else for (auto &member : context.party) names.add(member.tag, member.id);
        context.byTag = [this](std::string_view tag, int i) { return names.find(tag, i); };
        context.lookupObject = [this](unsigned id) -> const ScriptObject * {
            const auto it = objects.find(id);
            return it != objects.end() ? &it->second : nullptr;
        };
    }
};

struct Totals {
    unsigned links{}, unavailable{}, executed{}, scripted{}, passed{}, resolved{}, custom{}, attacks{}, queued{};
    unsigned inactive{}, rejected{}, side{}, hints{}, instructions{}, commands{}, multiple{};
    unsigned digest{2166136261u};
    std::map<std::string, unsigned> errors;
    const Module *module{};
    unsigned delivered{}, moduleInstructions{}, moduleCommands{}, moduleSignals{};
    unsigned moduleTargets{}, mapRequests{}, visible{}, partyPickers{}, encounterReturns{}, activatedPins{};
    unsigned cutscenes{}, preloads{}, plotReads{}, plotScripts{};
    unsigned worksheetReads{}, popups{};
    unsigned hostilityChanges{}, minimapLinks{};
    std::map<std::string, unsigned> moduleErrors;
    void receive(const AreaContext &context, const Signal &signal, const TravelState *initial = nullptr)
    {
        if (!module || signal.recipient != context.module.id) return;
        if (initial) ++moduleTargets;
        try {
            auto effects = module->receive(context, signal);
            ++delivered;
            moduleInstructions += effects.instructions;
            moduleCommands += effects.commands;
            moduleSignals += unsigned(effects.queued.size());
            plotReads += effects.plotReads;
            plotScripts += effects.plotScripts;
            worksheetReads += effects.worksheetReads;
            popups += unsigned(effects.popups.size());
            hostilityChanges += unsigned(effects.groupChanges.size());
            minimapLinks += unsigned(effects.minimapLinks.size());
            if (effects.cutscene) {
                ++cutscenes;
                check(module->cutscenes.count(key(effects.cutscene->resource)), "Unknown cutscene request");
            }
            preloads += effects.preloadCharacterCreation;
            if (initial) {
                ++mapRequests;
                auto after = *initial;
                after.apply(effects.map, context.area.tag);
                visible += after.visible;
                partyPickers += effects.showPartyPicker;
                encounterReturns += after.travelStatus == 2;
                for (auto &[id,pin] : after.locations)
                    activatedPins += pin.recent && !initial->locations.at(id).recent;
            }
        } catch (const UnsupportedScript &e) {
            ++moduleErrors[std::to_string(signal.event.type) + " " + e.what()];
        }
    }
    void mix(unsigned value) { digest = (digest ^ value) * 16777619u; }
    void report() const
    {
        std::printf("placements=%u no_action=%u executed=%u scripts=%u nested=%u transitions=%u "
                    "resolved=%u custom_resolved=%u hints=%u instructions=%u commands=%u check=%08x\n",
                    links, unavailable, executed, scripted, multiple, passed, resolved, custom,
                    hints, instructions, commands, digest);
        std::printf("inactive_checks=%u rejection_checks=%u opposite_side_checks=%u\n", inactive, rejected, side);
        std::printf("attack_orders=%u deferred_signals=%u\n", attacks, queued);
        for (const auto &[reason,count] : errors) std::printf("blocked=%u %s\n", count, reason.c_str());
        if (module) {
            std::printf("delivered=%u module_instructions=%u module_commands=%u module_signals=%u\n",
                        delivered, moduleInstructions, moduleCommands, moduleSignals);
            std::printf("map_requests=%u visible=%u party_pickers=%u encounter_returns=%u new_pins=%u "
                        "cutscenes=%u preloads=%u\n", mapRequests, visible, partyPickers,
                        encounterReturns, activatedPins, cutscenes, preloads);
            for (const auto &[reason,count] : moduleErrors)
                std::printf("pending=%u event=%s\n", count, reason.c_str());
            std::printf("plot_reads=%u plot_scripts=%u\n", plotReads, plotScripts);
            std::printf("worksheet_reads=%u popups=%u\n", worksheetReads, popups);
            std::printf("hostility_changes=%u minimap_links=%u\n", hostilityChanges, minimapLinks);
        }
    }
};

void test(const Interactions &rules, const world::Area &area, const world::Object &object,
          const AreaContext &context, const Index &index, Totals &total, const TravelState *travel = nullptr)
{
    const auto link = area.configuredLink(object);
    if (!link || object.type != world::Type::placeable) return;
    ++total.links;
    const int action = rules.action(object, 0);
    if (!action || object.interactive == 0) { ++total.unavailable; return; }
    const bool core = world::equal(area.text(object.script), "placeable_core");
    const auto actor = context.hero;
    std::optional<UseOrder> pending;
    if (object.active) {
        const auto order = rules.order(object, context.owner.id, actor, 0);
        if (action == ScriptConst::PLACEABLE_ACTION_DESTROY) {
            check(order.command == ScriptConst::COMMAND_TYPE_ATTACK && order.queuePosition == 1 &&
                  !order.actorClick && order.target == context.owner.id, "Invalid destruction order");
            ++total.attacks;
            return;
        }
        check(order.command == ScriptConst::COMMAND_TYPE_USE_OBJECT && order.actorClick &&
              order.actorClick->creator == actor && order.actorClick->target == context.owner.id &&
              order.actorClick->integers.at(0) == action, "Invalid use order");
        pending = order;
    }
    AreaEffects result;
    try {
        if (pending) {
            auto arrival = rules.arrive(area, object, context, *pending, false);
            check(arrival.has_value(), "Unchanged use order became stale");
            result = std::move(*arrival);
        } else {
            // Isolate the handler's own inactive check. Such an object is
            // never offered as an actionable order to the player.
            result = rules.use(area, object, context, actor, 0, false);
        }
    }
    catch (const UnsupportedScript &e) {
        ++total.errors[e.what()];
        return;
    }
    ++total.executed;
    total.scripted += result.scripts;
    total.commands += result.commands;
    total.instructions += result.instructions;
    total.plotReads += result.plotReads;
    total.plotScripts += result.plotScripts;
    total.worksheetReads += result.worksheetReads;
    total.popups += unsigned(result.popups.size());
    total.hostilityChanges += unsigned(result.groupChanges.size());
    total.minimapLinks += unsigned(result.minimapLinks.size());
    total.multiple += result.scripts > 1;
    if (result.hint) {
        ++total.hints;
        const auto &rows = rules.rowIds.at(result.hint->table);
        check(std::find(rows.begin(), rows.end(), result.hint->id) != rows.end(), "Invalid loading hint");
    }
    total.mix(result.instructions);
    total.mix(result.commands);
    total.mix(result.transition.has_value());
    for (auto &signal : result.queued) {
        ++total.queued;
        total.mix(signal.event.type);
        total.receive(context, signal, travel);
        if (core) {
            check(signal.source == context.owner.id && signal.recipient == context.module.id &&
                  signal.event.creator == signal.source && signal.event.strings.size() == 7 &&
                  world::equal(signal.event.strings[0], link.area) && !result.transition,
                  "Incorrect queued module event");
        }
    }
    if (result.transition) {
        ++total.passed;
        const auto &target = *result.transition;
        check(target.source == context.owner.id && object.active, "Invalid transition owner");
        if (core) check(world::equal(link.area, target.area) && world::equal(link.waypoint, target.waypoint),
                        "Script disagrees with the configured area or waypoint");
        for (unsigned char c : target.area) total.mix(c);
        for (unsigned char c : target.waypoint) total.mix(c);
        if (index.resolves(target)) {
            ++total.resolved;
            if (!core) ++total.custom;
        }
    }
    if (!core || action != ScriptConst::PLACEABLE_ACTION_AREA_TRANSITION || !object.active) return;
    auto copy = object;
    copy.active = 0;
    auto inactive = rules.use(area, copy, context, actor, 0, false);
    check(!inactive.transition && !inactive.action && inactive.locals.empty() && inactive.queued.empty(),
          "Inactive use changed state");
    ++total.inactive;
    if (!result.transition) return;
    auto denied = context;
    denied.canEnter = [](const Transition &) { return false; };
    auto rejected = rules.use(area, object, denied, actor, 0, false);
    check(!rejected.transition, "Unregistered area admitted");
    ++total.rejected;
    const auto opposite = rules.use(area, object, context, actor, 0, true);
    check(opposite.transition && opposite.transition->area == result.transition->area &&
          opposite.transition->waypoint == result.transition->waypoint, "Side changed the area link");
    ++total.side;
}
} // namespace

int replayAreas(int argc, char **argv)
{
    int arg = 4;
    const char *modulePath = nullptr, *plotPath = nullptr, *bankPath = nullptr, *tablePath = nullptr;
    if (arg + 1 < argc && std::string_view(argv[arg]) == "--module") {
        modulePath = argv[arg+1];
        arg += 2;
    }
    if (modulePath && arg + 2 < argc && std::string_view(argv[arg]) == "--plots") {
        plotPath = argv[arg+1];
        bankPath = argv[arg+2];
        arg += 3;
    }
    if (arg + 1 < argc && std::string_view(argv[arg]) == "--tables") {
        tablePath = argv[arg+1];
        arg += 2;
    }
    if (argc < 4 || argc > arg+1 || (argc == arg+1 && argv[arg][0] == '-')) {
        std::fprintf(stderr, "usage: dao_interaction_replay PRIVATE.dva AREAS PRIVATE.dvi "
                     "[--module PRIVATE.dvm [--plots PRIVATE.dvp PRIVATE.dvs]] "
                     "[--tables PRIVATE.dvg] [AREA_RESOURCE]\n");
        return 2;
    }
    const auto bytes = read(argv[1]);
    const auto rules = Interactions::decode(bytes);
    check(rules.encode() == bytes, "Interaction pack encoding mismatch");
    const auto actors = Replay::decode(read(argv[3]));
    Index index;
    for (const auto &name : rules.areas) index.add(world::Area::read(argv[2], name));
    auto context = prepare(actors.saves.front(), index);
    Totals total;
    std::optional<Module> module;
    std::optional<Plots> plots;
    std::optional<ScriptBank> bank;
    std::optional<Worksheets> tables;
    if (tablePath) {
        tables.emplace(tablePath);
        context.worksheets = &*tables;
        std::printf("worksheets=%zu cached_bytes=%zu\n", tables->count(), tables->cachedBytes());
    }
    if (plotPath) {
        plots = Plots::decode(read(plotPath));
        bank.emplace(bankPath);
        check(plots->saves.empty() || plots->saves.size() == actors.saves.size(), "Plot snapshot count mismatch");
        context.plots = &*plots;
        context.bank = &*bank;
        if (!plots->saves.empty()) context.plotSnapshot = 0;
        std::printf("plots=%zu snapshots=%zu indexed=%zu largest=%u\n", plots->definitions.size(),
                    plots->saves.size(), bank->count(), bank->largest());
        for (unsigned i = 0; i <= plots->saves.size(); ++i) {
            unsigned set = 0;
            for (auto &[guid, plot] : plots->definitions)
                for (unsigned flag = 0; flag < 128; ++flag) set += plots->stored(plot, flag, i - 1);
            std::printf("plot_state=%u bits_set=%u\n", i, set);
        }
    }
    if (modulePath) {
        module = Module::decode(read(modulePath));
        total.module = &*module;
        check(index.find(module->arrival.area) == module->arrival.areaList, "Campaign entry mismatch");
        context.module = module->instantiate(context.module.id);
        // Default settings on a fresh portable profile. Never read the
        // owner's real DragonAge.ini, a path, or any online option.
        context.readSetting = [](std::string_view, std::string_view) { return std::string{}; };
        context.rowIds = [&](int table, std::string_view) -> const std::vector<int> & {
            const auto it = rules.rowIds.find(table);
            if (it == rules.rowIds.end()) throw UnsupportedScript("Missing campaign table " + std::to_string(table));
            return it->second;
        };
        // Isolated startup probes. The campaign does not yet have an
        // active area or party while selecting a shared character stage.
        AreaContext initial;
        Hostility groups;
        initial.hostility = &groups;
        initial.module = context.module;
        const std::vector<PoolMember> emptyPool;
        initial.pool = &emptyPool;
        initial.plots = context.plots;
        initial.bank = context.bank;
        initial.worksheets = context.worksheets;
        initial.rowIds = context.rowIds;
        initial.canEnter = context.canEnter;
        initial.random = context.random;
        initial.milliseconds = context.milliseconds;
        initial.readSetting = context.readSetting;
        ReplayScene scene;
        scene.bind(*module, initial);
        total.receive(initial, module->charStage(initial.module.id));
        for (auto &signal : module->initialEvents(initial.module.id, false)) total.receive(initial, signal);
        if (plots && tables) {
            // Also run all three as a single transaction with state carried
            // across handlers. Keep these counts separate from isolated probes.
            auto live = startNewGame(*module, initial);
            check(live.events.size() == 3 &&
                  live.events[0].type == ScriptConst::EVENT_TYPE_MODULE_GETCHARSTAGE &&
                  live.events[1].type == ScriptConst::EVENT_TYPE_MODULE_LOAD &&
                  live.events[2].type == ScriptConst::EVENT_TYPE_MODULE_START, "Bad startup order");
            const auto stage = world::Area::read(argv[2], live.stage.area);
            check(tables->named(live.stage.picker) >= 0, "Unknown party table");
            unsigned partyCount = 0, assigned = 0, named = 0, animated = 0;
            for (auto &save : actors.saves) if (save.pool) {
                const auto layout = stageParty(stage, *tables, live.stage.picker, *save.pool, save.leader);
                auto camera = layout.camera(960.f/544);
                check(camera.fieldOfViewDegrees > 0, "Invalid stage camera");
                for (auto &entry : layout.entries) {
                    ++partyCount;
                    assigned += entry.placed;
                    named += entry.named;
                    animated += !entry.animation.empty();
                }
            }
            if (partyCount) std::printf("picker_actors=%u placed=%u named=%u animation_refs=%u\n",
                                        partyCount, assigned, named, animated);
            std::printf("startup_events=%zu groups=%zu minimaps=%zu stage_objects=%zu picker_rows=%zu\n",
                        live.events.size(), live.hostility.count(), live.minimapLinks.size(), stage.objects.size(),
                        tables->rowIds(tables->named(live.stage.picker)).size());
            for (auto &event : live.events) {
                auto &result = event.effects;
                scene.travel.apply(result.map, {});
                if (result.cutscene)
                    check(module->cutscenes.count(key(result.cutscene->resource)), "Missing startup cutscene");
                std::printf("startup_event=%d instructions=%u commands=%u locals=%zu groups=%zu maps=%zu "
                            "minimaps=%zu signals=%zu cutscene=%d preload=%d\n",
                            event.type, result.instructions, result.commands,
                            result.locals.size()+result.strings.size(), result.groupChanges.size(),
                            result.map.size(), result.minimapLinks.size(), result.queued.size(),
                            int(bool(result.cutscene)), int(result.preloadCharacterCreation));
            }
            std::printf("startup_primary=%d secondary=%d map_visible=%d\n",
                        scene.travel.primary != ~0u, scene.travel.secondary != ~0u, scene.travel.visible);
        }
    }
    const auto areaFilter = arg == argc ? nullptr : argv[arg];
    for (const auto &name : rules.areas) {
        if (areaFilter && name != areaFilter) continue;
        const auto area = world::Area::read(argv[2], name);
        if (!module) {
            for (auto &obj : area.objects) test(rules, area, obj, context, index, total);
            continue;
        }
        auto current = context;
        current.area.tag = area.text(area.objects.front().tag);
        current.area.type = ScriptConst::OBJECT_TYPE_AREA;
        current.area.active = true;
        ReplayScene scene;
        scene.bind(*module, current);
        std::vector<unsigned> ids(area.objects.size(), ~0u);
        for (size_t i = 1; i < area.objects.size(); ++i) {
            auto &obj = area.objects[i];
            using world::Type;
            if (obj.type != Type::waypoint && obj.type != Type::trigger && obj.type != Type::placeable &&
                obj.type != Type::creature && obj.type != Type::store) continue;
            int type = obj.type == Type::waypoint ? ScriptConst::OBJECT_TYPE_WAYPOINT :
                       obj.type == Type::trigger ? ScriptConst::OBJECT_TYPE_TRIGGER :
                       obj.type == Type::placeable ? ScriptConst::OBJECT_TYPE_PLACEABLE :
                       obj.type == Type::creature ? ScriptConst::OBJECT_TYPE_CREATURE :
                       ScriptConst::OBJECT_TYPE_STORE;
            ids[i] = scene.add(area.text(obj.tag), type, obj.active != 0);
        }
        for (size_t i = 1; i < area.objects.size(); ++i) {
            current.owner.id = ids[i];
            test(rules, area, area.objects[i], current, index, total, &scene.travel);
        }
    }
    total.report();
    if (tables) std::printf("worksheet_page_reads=%llu\n", (unsigned long long)tables->pageReads());
    if (module) {
        check(total.mapRequests == total.moduleTargets, "Incomplete module delivery");
        check(total.visible + total.partyPickers == total.mapRequests, "Missing or conflicting travel UI");
        check(total.delivered > total.mapRequests, "No startup handler completed");
    }
    check(total.resolved && total.inactive && total.rejected && total.side, "No validated area transitions");
    return 0;
}
} // namespace dao::vita::campaign

int main(int argc, char **argv) try
{
    return dao::vita::campaign::replayAreas(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
