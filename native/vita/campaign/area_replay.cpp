#include "replay_scene.h"
#include "adventure/random.h"
#include "campaign/interaction.h"
#include "campaign/catalog.h"
#include "campaign/combat.h"
#include "campaign/module.h"
#include "campaign/plots.h"
#include "campaign/bank.h"
#include "campaign/worksheets.h"
#include "campaign/startup.h"
#include "campaign/party.h"
#include "campaign/stage.h"
#include "campaign/talk.h"
#include "campaign/dialog.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
using namespace replay;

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

struct TriggerTotals {
    unsigned attempted{}, delivered{}, instructions{}, signals{}, writes{};
    unsigned animated{}, removals{};
    std::map<std::pair<int,int>,unsigned> clips;
    std::map<std::string, unsigned> blocked;
    void test(const Interactions &rules, const world::Area &area, const world::Object &row,
              const AreaContext &context)
    {
        if (row.type != world::Type::trigger || !row.script || !row.active || row.points < 3) return;
        for (bool entering : {true, false}) {
            ++attempted;
            try {
                auto effects = rules.crossing(area, row, context, context.hero, entering);
                ++delivered;
                instructions += effects.instructions;
                signals += unsigned(effects.queued.size());
                writes += unsigned(effects.plotChanges.size());
                animated += unsigned(effects.activationAnimations.size());
                removals += unsigned(effects.removals.size());
                if (context.effects) context.effects->validateRemovals(effects.removals);
                for (const auto &op : effects.activationAnimations)
                    ++clips[{op.animation,op.visual}];
            } catch (const UnsupportedScript &e) {
                ++blocked[e.what()];
            }
        }
    }
    void report() const
    {
        std::printf("trigger_probes=%u completed=%u instructions=%u queued=%u plot_writes=%u\n",
                    attempted, delivered, instructions, signals, writes);
        std::printf("trigger_animations=%u removals=%u\n",animated,removals);
        for (const auto &[clip,count] : clips)
            std::printf("trigger_animation=%d visual=%d requests=%u\n",clip.first,clip.second,count);
        for (const auto &[reason, count] : blocked)
            std::printf("trigger_blocked=%u %s\n", count, reason.c_str());
    }
};

// Isolate the command event handlers on actual saved actor pairs. This
// deliberately bypasses approach, visibility, animation and pathfinding.
// Only a hand populated by a completed pending handler can raise impact.
// Each attempted order has isolated state. A signal during the order
// observes the preceding script's writes, including writes to other actors.
struct AttackTrial {
    CombatState combat;
    PerceptionState perception;
    ActiveEffects active;
    PropertyState stats;
    std::map<unsigned,ScriptObject> edited;

    explicit AttackTrial(AreaContext &input) : active(*input.effects), stats(*input.statistics)
    {
        input.combat = &combat;
        input.perception = &perception;
        input.effects = &active;
        input.statistics = &stats;
        input.scriptEffects = true;
        // This script-only probe requests the full-detail presentation
        // path. It does not measure visibility or actual rendering.
        input.modelLod = [](unsigned) { return 0u; };
        input.lookupObject = [this,base = input.lookupObject](unsigned id) -> const ScriptObject * {
            if (auto it = edited.find(id); it != edited.end()) return &it->second;
            return base(id);
        };
    }
    void apply(AreaContext &context, const AreaEffects &updates)
    {
        std::set<unsigned> touched;
        auto note = [&](const auto &ops) {
            for (const auto &op : ops) touched.insert(op.object);
        };
        note(updates.locals);
        note(updates.objectLocals);
        note(updates.reals);
        note(updates.strings);
        for (auto id : touched) {
            if (id == context.module.id) updates.applyLocals(id,context.module.locals);
            else if (id == context.area.id) updates.applyLocals(id,context.area.locals);
            else {
                const auto *obj = context.lookupObject(id);
                check(obj,"Unknown attack local owner");
                auto &value = edited.try_emplace(id,*obj).first->second;
                updates.applyLocals(id,value.locals);
                if (context.owner.id == id) context.owner.locals = value.locals;
            }
        }
        combat.apply(updates.combat);
        perception.apply(updates.perception);
        active.applyChanges(updates.applications,updates.removals);
        stats.apply(updates.propertyChanges);
    }
};

struct AttackTotals {
    struct EventCounts {
        unsigned attempts{}, completed{}, silent{}, sounds{};
    };
    std::map<int,EventCounts> events;
    std::map<int,unsigned> results, signalTypes, applicationTypes, orderTypes;
    unsigned actors{}, loadouts{}, ranged{}, hostiles{}, unknownHealth{}, records{};
    unsigned attempted{}, delivered{}, silent{}, instructions{}, signals{}, queuedOrders{}, applications{};
    unsigned consumed{};
    unsigned floatAdvances{}, deferred{}, statWrites{};
    std::deque<Signal> posted;
    unsigned healthWrites{}, decreases{}, invalidated{}, indicators{};
    unsigned facings{}, transitions{}, overlays{};
    double healthLost{};
    std::map<std::pair<int,std::string>,unsigned> blocked;

    bool testEvent(AreaContext &context, AttackTrial &trial, const AreaEvent &event)
    {
        static int lastCommand, lastArguments;
        lastCommand = lastArguments = 0;
        context.observe = [](int id, int argc) { lastCommand = id; lastArguments = argc; };
        ++attempted;
        auto &counts = events[event.type];
        ++counts.attempts;
        try {
            context.handler = eventHandler(context,event);
            if (context.handler.empty()) { ++silent; ++counts.silent; return false; }
            auto effects = Scripts{}.dispatch(context,event);
            trial.apply(context,effects);
            if (effects.nextEffectId) context.nextEffectId = *effects.nextEffectId;
            if (effects.floatSeed) { ++floatAdvances; context.floatSeed = *effects.floatSeed; }
            if (effects.nextCommandSequence) context.nextCommandSequence = *effects.nextCommandSequence;
            if (effects.nextCombatRandom) context.combatRandom = *effects.nextCombatRandom;
            if (effects.pause) context.paused = *effects.pause;
            statWrites += unsigned(effects.propertyChanges.size());
            for (const auto &op : effects.propertyChanges) if (op.id == ScriptConst::PROPERTY_DEPLETABLE_HEALTH) {
                ++healthWrites;
                if (op.previous.current > op.next.current) {
                    ++decreases;
                    healthLost += op.previous.current - op.next.current;
                }
            }
            consumed += effects.randomConsumed;
            context.random.erase(context.random.begin(),context.random.begin()+effects.randomConsumed);
            for (const auto &op : effects.queued) {
                ++signalTypes[op.event.type];
                if (op.delay > 0) ++deferred;
                else posted.push_back(op);
            }
            for (const auto &op : effects.applications) {
                ++applicationTypes[op.effect.type];
                invalidated += op.effect.invalid;
            }
            indicators += unsigned(effects.damageIndicators.size());
            ++counts.completed;
            counts.sounds += unsigned(effects.soundSets.size());
            ++delivered;
            instructions += effects.instructions;
            signals += unsigned(effects.queued.size());
            queuedOrders += unsigned(effects.orders.size());
            for (const auto &order : effects.orders) ++orderTypes[order.command.type];
            facings += unsigned(effects.facings.size());
            transitions += unsigned(effects.combatTransitions.size());
            overlays += unsigned(effects.overlays.size());
            applications += unsigned(effects.applications.size());
            return true;
        } catch (const UnsupportedScript &e) {
            ++blocked[{event.type,e.what()}];
            return false;
        } catch (const std::runtime_error &) {
            std::fprintf(stderr,"attack_event=%d last_command=%d argc=%d\n",event.type,lastCommand,lastArguments);
            throw;
        }
    }
    void followSignals(AreaContext &input, AttackTrial &trial)
    {
        unsigned remaining = 256;
        while (!posted.empty()) {
            check(remaining-- > 0, "Unbounded combat signal cascade");
            auto next = std::move(posted.front());
            posted.pop_front();
            const auto *actor = input.lookupObject(next.recipient);
            if (!actor || actor->type != ScriptConst::OBJECT_TYPE_CREATURE) {
                ++deferred;
                continue;
            }
            if (input.owner.id != next.recipient) input.owner = *actor;
            if (next.event.target == ~0u) next.event.target = next.recipient;
            testEvent(input,trial,next.event);
        }
    }
    void sample(AreaContext context, const Scene &scene, unsigned rounds, bool enemies)
    {
        check(context.hostility && context.groupMember && context.inventory && context.bank &&
              context.worksheets && context.effects && context.statistics && context.lookupObject,
              "Incomplete attack snapshot");
        // Continue the original RNG streams across orders. Each trial
        // reads the original saved positions and living actors.
        adventure::GameRandom random{{10000000,10000001,10000002,10000003}};
        auto inParty = [&](unsigned id) {
            return std::any_of(context.party.begin(),context.party.end(),[=](const auto &m) { return m.id == id; });
        };
        std::vector<unsigned> candidates;
        if (!enemies) {
            for (const auto &member : context.party) candidates.push_back(member.id);
        } else {
            for (const auto &[id,obj] : scene.registry.objects) {
                if (obj.type != ScriptConst::OBJECT_TYPE_CREATURE || !obj.active ||
                    !scene.groups.count(id) || !scene.positions.count(id) || inParty(id)) continue;
                const auto source = context.groupMember(id);
                for (const auto &target : context.party)
                    if (context.hostility->hostile(source,context.groupMember(target.id))) {
                        candidates.push_back(id);
                        break;
                    }
            }
        }
        for (auto member : candidates) {
            auto attacker = scene.registry.objects.find(member);
            if (attacker == scene.registry.objects.end() || !attacker->second.active) continue;
            auto health = scene.alive.find(member);
            if (health == scene.alive.end() || !health->second) continue;
            ++actors;
            context.owner = attacker->second;
            const auto group = context.groupMember(member);
            try {
                const auto setup = AttackSetup::load(context,member);
                ++loadouts;
                ranged += setup.ranged;
            } catch (const UnsupportedScript &e) {
                ++blocked[{0,e.what()}];
                continue;
            }
            for (const auto &[target,row] : scene.registry.objects) {
                if (enemies && !inParty(target)) continue;
                if (row.type != ScriptConst::OBJECT_TYPE_CREATURE || !row.active ||
                    (!scene.groups.count(target) && !inParty(target)) || !scene.positions.count(target)) continue;
                if (!context.hostility->hostile(group,context.groupMember(target))) continue;
                auto alive = scene.alive.find(target);
                if (alive == scene.alive.end()) { ++unknownHealth; continue; }
                if (!alive->second) continue;
                ++hostiles;
                const auto order = enemies ? AttackOrder{member,target,0,false} : AttackOrder::player(member,target);
                for (unsigned round = 0; round < rounds; ++round) {
                    auto input = context;
                    AttackTrial trial(input);
                    auto preview = random;
                    const auto prior = consumed;
                    input.random.resize(128);
                    for (auto &word : input.random) word = preview.next();
                    // Isolated order, with no follow-up orders behind it.
                    input.pendingCommandCount = [](unsigned) { return 0u; };
                    if (order.playerIssued) {
                        testEvent(input,trial,order.added());
                        testEvent(input,trial,order.received());
                    }
                    trial.combat.begin(order);
                    if (testEvent(input,trial,order.pending())) {
                        for (unsigned hand : {0u,1u}) {
                            const auto signal = trial.combat.find(member)->impact(hand);
                            if (!signal) continue;
                            ++records;
                            ++results[signal->event.integers.at(0)];
                            testEvent(input,trial,signal->event);
                        }
                    }
                    followSignals(input,trial);
                    context.floatSeed = input.floatSeed;
                    context.combatRandom = input.combatRandom;
                    for (auto i = prior; i < consumed; ++i) random.next();
                }
            }
        }
    }
    void report() const
    {
        std::printf("attack_actors=%u loadouts=%u ranged=%u hostile_pairs=%u unknown_health=%u records=%u\n",
                    actors,loadouts,ranged,hostiles,unknownHealth,records);
        std::printf("attack_probes=%u completed=%u silent=%u instructions=%u signals=%u orders=%u applications=%u\n",
                    attempted,delivered,silent,instructions,signals,queuedOrders,applications);
        for (const auto &[key,count] : blocked)
            std::printf("attack_blocked=%u event=%d %s\n",count,key.first,key.second.c_str());
        for (const auto &[event,counts] : events)
            std::printf("attack_event=%d attempted=%u completed=%u silent=%u sound_requests=%u\n",
                        event,counts.attempts,counts.completed,counts.silent,counts.sounds);
        if (hostiles) std::printf("attack_random_words=%u float_rng_events=%u deferred=%u stat_writes=%u\n",
                                  consumed,floatAdvances,deferred,statWrites);
        if (hostiles) std::printf("attack_health_writes=%u decreases=%u health_lost=%.6f invalidated=%u indicators=%u\n",
                                  healthWrites,decreases,healthLost,invalidated,indicators);
        for (auto [type,count] : results) std::printf("attack_result=%d records=%u\n",type,count);
        for (auto [type,count] : signalTypes) std::printf("attack_signal=%d count=%u\n",type,count);
        for (auto [type,count] : applicationTypes) std::printf("attack_effect=%d count=%u\n",type,count);
        for (auto [type,count] : orderTypes) std::printf("attack_order=%d count=%u\n",type,count);
        if (hostiles) std::printf("attack_facings=%u combat_transitions=%u overlays=%u\n",
                                  facings,transitions,overlays);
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
    TalkTables talk;
    if (arg + 2 < argc && std::string_view(argv[arg]) == "--talk") {
        talk.add(argv[arg+1]);
        talk.add(argv[arg+2]);
        arg += 3;
    }
    std::optional<DialogBank> dialogs;
    if (arg + 1 < argc && std::string_view(argv[arg]) == "--dialogs") {
        dialogs.emplace(argv[arg+1]);
        arg += 2;
    }
    const bool crossings = arg < argc && std::string_view(argv[arg]) == "--triggers";
    const bool enemies = arg < argc && std::string_view(argv[arg]) == "--enemy-attacks";
    const bool attacks = enemies || (arg < argc && std::string_view(argv[arg]) == "--attacks");
    if (crossings || attacks) ++arg;
    unsigned rounds = 1;
    if (attacks && arg+2 <= argc && std::string_view(argv[arg]) == "--rounds") {
        const std::string_view value(argv[arg+1]);
        const auto end = value.data()+value.size();
        const auto parsed = std::from_chars(value.data(),end,rounds);
        check(parsed.ec == std::errc{} && parsed.ptr == end && rounds && rounds <= 64, "Invalid round count");
        arg += 2;
    }
    std::optional<SavedObjects> saved;
    std::optional<ActiveEffects> effects;
    unsigned slot = 0;
    if ((crossings || attacks) && arg+3 <= argc && std::string_view(argv[arg]) == "--objects") {
        const std::string_view value(argv[arg+2]);
        const auto end = value.data()+value.size();
        const auto parsed = std::from_chars(value.data(), end, slot);
        check(parsed.ec == std::errc{} && parsed.ptr == end, "Invalid snapshot index");
        saved = SavedObjects::read(argv[arg+1], slot);
        arg += 3;
        if (arg+2 == argc && std::string_view(argv[arg]) == "--effects") {
            effects = ActiveEffects::read(argv[arg+1], slot);
            arg += 2;
        }
        check(arg == argc, "Unknown saved trigger replay option");
    }
    if (argc < 4 || argc > arg+1 || (argc == arg+1 && argv[arg][0] == '-') ||
        ((crossings || attacks) && (!modulePath || !plotPath)) ||
        (attacks && (!tablePath || !saved || !effects))) {
        std::fprintf(stderr, "usage: dao_interaction_replay PRIVATE.dva AREAS PRIVATE.dvi "
                     "[--module PRIVATE.dvm [--plots PRIVATE.dvp PRIVATE.dvs]] "
                     "[--tables PRIVATE.dvg] [--talk SINGLE.tlk CORE.tlk] [--dialogs PRIVATE.dvc] "
                     "[--triggers | --attacks | --enemy-attacks] [--rounds N] "
                     "[AREA_RESOURCE | --objects PRIVATE.dvo INDEX [--effects PRIVATE.dve]]\n");
        return 2;
    }
    const auto bytes = read(argv[1]);
    const auto rules = Interactions::decode(bytes);
    check(rules.encode() == bytes, "Interaction pack encoding mismatch");
    const auto actors = Replay::decode(read(argv[3]));
    Index index;
    for (const auto &name : rules.areas) index.add(world::Area::read(argv[2], name));
    check(slot < actors.saves.size(), "Missing actor snapshot");
    auto context = prepare(actors.saves.at(slot), index);
    if (dialogs) context.dialog = [&](const std::string &name) { return dialogs->load(name); };
    if (talk.count()) context.localized = [&](unsigned id) { return talk.find(id).value_or(""); };
    Totals total;
    TriggerTotals triggers;
    AttackTotals combat;
    std::optional<Module> module;
    std::optional<Plots> plots;
    std::optional<ScriptBank> bank;
    std::optional<Worksheets> tables;
    std::optional<PropertyState> statistics;
    if (tablePath) {
        tables.emplace(tablePath);
        context.worksheets = &*tables;
        statistics.emplace(*tables);
        context.statistics = &*statistics;
        std::printf("worksheets=%zu cached_bytes=%zu\n", tables->count(), tables->cachedBytes());
    }
    if (plotPath) {
        plots = Plots::decode(read(plotPath));
        bank.emplace(bankPath);
        check(plots->saves.empty() || plots->saves.size() == actors.saves.size(), "Plot snapshot count mismatch");
        context.plots = &*plots;
        context.bank = &*bank;
        if (saved) check(slot < plots->saves.size(), "Missing plot snapshot");
        if (!plots->saves.empty()) context.plotSnapshot = slot;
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
    const auto restoredArea = saved ? index.find(saved->areaTag) : std::string{};
    if (saved) check(!restoredArea.empty(), "Unknown saved area");
    for (const auto &name : rules.areas) {
        if (areaFilter && name != areaFilter) continue;
        if (saved && name != restoredArea) continue;
        auto area = world::Area::read(argv[2], name);
        if (!module) {
            for (auto &obj : area.objects) test(rules, area, obj, context, index, total);
            continue;
        }
        auto current = context;
        Scene scene;
        scene.load(current, area, *module, actors.saves.at(slot), saved ? &*saved : nullptr,
                   effects ? &*effects : nullptr);
        if (saved) saved->applyPlacements(area, saved->match(area));
        if (attacks) {
            combat.sample(current,scene,rounds,enemies);
            continue;
        }
        for (size_t i = 1; i < area.objects.size(); ++i) {
            current.owner.id = scene.ids[i];
            if (saved) {
                if (current.owner.id == ~0u) continue;
                current.owner = scene.registry.objects.at(current.owner.id);
            }
            if (crossings) triggers.test(rules, area, area.objects[i], current);
            else test(rules, area, area.objects[i], current, index, total, &scene.registry.travel);
        }
    }
    if (attacks) {
        combat.report();
        std::printf("snapshot=%u\n",slot);
        return 0;
    }
    if (crossings) {
        triggers.report();
        if (!saved) check(triggers.attempted != 0, "No active trigger scripts");
        else std::printf("snapshot=%u\n", slot);
        return 0;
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
