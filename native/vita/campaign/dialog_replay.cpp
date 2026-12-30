#include "replay_scene.h"
#include "adventure/random.h"
#include "campaign/bank.h"
#include "campaign/dialog.h"
#include "campaign/interaction.h"
#include "campaign/talk.h"
#include "campaign/search.h"
#include "campaign/worksheets.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace dao::vita::campaign::replay {
namespace {
struct Totals {
    unsigned owners{}, active{}, missing{}, walks{}, ended{}, unavailable{}, bounded{}, lines{}, options{};
    unsigned visible{}, instructions{}, scriptCount{}, plotReads{}, plotScripts{}, plotWrites{}, persistent{};
    unsigned actorSwitches{}, signals{}, missingText{}, digest{2166136261u};
    unsigned randomWords{}, inventoryTurns{}, stores{};
    std::map<std::string, unsigned> blocked;
    void mix(unsigned value) { digest = (digest ^ value) * 16777619u; }
};

void walk(Totals &total, const Scripts &scripts, const TalkTables &talk, AreaContext context,
          Scene &scene, unsigned owner, std::shared_ptr<const Dialog> graph, bool last,
          const Snapshot &snapshot)
{
    ++total.walks;
    static int lastCommand;
    context.observe = [](int id, int) { lastCommand = id; };
    context.owner = scene.registry.objects.at(owner);
    context.gameMode = ScriptConst::GM_DIALOG;
    PlotState state;
    context.livePlots = &state;
    PropertyState stats = *context.statistics;
    context.statistics = &stats;
    Progression progression;
    if (context.progression) progression = *context.progression;
    context.progression = &progression;
    std::optional<Inventory> inventory;
    std::set<unsigned> changedQueues;
    if (context.inventory) {
        inventory = *context.inventory;
        context.inventory = &*inventory;
        // These walks begin immediately after a save load. A previous
        // command is not persisted by CCObject. Once a script changes
        // the queue, only the live host can tell which command is current.
        context.actorCommand = [&](unsigned id, bool previous) -> std::optional<ActorCommand> {
            const auto it = inventory->holders.find(id);
            if (changedQueues.count(id) || it == inventory->holders.end() || !it->second.orders)
                throw UnsupportedScript("Missing saved command state");
            if (previous) return std::nullopt;
            return it->second.orders->current;
        };
        context.pendingCommandCount = [&](unsigned id) {
            const auto it = inventory->holders.find(id);
            if (changedQueues.count(id) || it == inventory->holders.end() || !it->second.orders)
                throw UnsupportedScript("Missing saved command count");
            return unsigned(it->second.orders->pending.size());
        };
    }
    Hostility groups;
    if (context.hostility) groups = *context.hostility;
    context.hostility = &groups;
    std::set<unsigned> history;
    if (context.plotSnapshot != ~0u && snapshot.seenLines) history = *snapshot.seenLines;
    const auto initialHistory = history.size();
    auto wallet = snapshot.money;
    if (wallet) context.money = [&](unsigned id) {
        if (!snapshot.findActor(id)) throw UnsupportedScript("Missing non-party balance");
        return *wallet;
    };
    DialogTurn turn;
    turn.history = &history;
    turn.hasText = [&](unsigned id) {
        auto text = talk.find(id);
        if (!text && id != ~0u && id != 0) ++total.missingText;
        return text && !text->empty();
    };
    DialogNearest nearest = [&](unsigned origin, auto tag, bool includeInactive) {
        return scene.nearest(origin, tag, includeInactive);
    };
    Conversation cursor(std::move(graph));
    // Each independent walk uses the same post-seed simulation state
    // as the combat probe. Only completed turns consume random input.
    adventure::GameRandom random{{10000000,10000001,10000002,10000003}};
    context.random.resize(512);
    for (unsigned i = 0; i < 128; ++i) {
        auto preview = random;
        for (auto &word : context.random) word = preview.next();
        const auto previous = cursor.current();
        AreaEffects effects;
        try {
            effects = scripts.converse(context, cursor, turn);
        } catch (const UnsupportedScript &e) {
            check(cursor.current() == previous, "Partially advanced conversation");
            ++total.blocked[e.what()];
            return;
        } catch (const std::runtime_error &e) {
            std::fprintf(stderr, "walk=%u turn=%u previous=%u last_command=%d\n",
                         total.walks, i, previous, lastCommand);
            throw;
        }
        total.instructions += effects.instructions;
        total.scriptCount += effects.scripts;
        total.plotReads += effects.plotReads;
        total.plotScripts += effects.plotScripts;
        total.plotWrites += unsigned(effects.plotChanges.size());
        total.actorSwitches += unsigned(effects.actorSwitches.size());
        total.signals += unsigned(effects.queued.size());
        total.randomWords += effects.randomConsumed;
        total.inventoryTurns += !effects.inventoryChanges.empty();
        total.stores += unsigned(effects.openStores.size());
        for (unsigned n = 0; n < effects.randomConsumed; ++n) random.next();
        state.apply(effects.plotChanges);
        stats.apply(effects.propertyChanges);
        progression.apply(effects);
        if (inventory) inventory->apply(effects.indestructible,effects.capacities,effects.inventoryChanges);
        for (const auto &entry : effects.clearCommands) changedQueues.insert(entry.first);
        for (const auto &entry : effects.orders) changedQueues.insert(entry.actor);
        scene.teams.apply(effects.teamChanges);
        for (const auto &change : effects.propertyChanges)
            if (change.id == ScriptConst::PROPERTY_DEPLETABLE_HEALTH)
                scene.alive[change.actor] = change.next.current >= 1.f;
        for (const auto &op : effects.moneyChanges) if (op.shared && wallet) *wallet = op.apply(*wallet);
        for (auto [id, enabled] : effects.interactionChanges) scene.interactive[id] = enabled;
        if (effects.floatSeed) context.floatSeed = *effects.floatSeed;
        history.insert(effects.seenLines.begin(), effects.seenLines.end());
        groups.apply(effects.groupChanges);
        effects.applyLocals(context.owner.id, context.owner.locals);
        effects.applyLocals(context.area.id, context.area.locals);
        effects.applyLocals(context.module.id, context.module.locals);
        for (auto &[id, actor] : scene.registry.objects) effects.applyLocals(id, actor.locals);
        for (auto &change : effects.actorSwitches) {
            const auto id = dialogActor(context, change.tag, true, nearest);
            const auto entry = scene.registry.objects.find(id);
            if (entry == scene.registry.objects.end() || entry->second.type != ScriptConst::OBJECT_TYPE_CREATURE)
                continue;
            entry->second.active = change.active;
            if (owner == id) context.owner.active = change.active;
        }
        if (cursor.ended()) {
            if (!i) ++total.unavailable;
            else ++total.ended;
            total.persistent += unsigned(history.size() - initialHistory);
            return;
        }
        const auto &row = cursor.line(cursor.current());
        total.mix(cursor.current());
        total.mix(row.text);
        total.mix(dialogSpeaker(context, row, nearest));
        total.mix(dialogListener(context, row, context.leader, nearest));
        ++total.lines;
        total.visible += turn.hasText(row.text);
        check(!cursor.choices().empty(), "Conversation has no response");
        for (auto reply : cursor.choices()) if (reply != Conversation::proceed) {
            check(cursor.line(reply).reply && turn.hasText(cursor.line(reply).text), "Unusable visible response");
            total.mix(reply);
            ++total.options;
        }
        turn.kind = DialogTurn::Kind::choose;
        turn.reply = last ? cursor.choices().back() : cursor.choices().front();
    }
    ++total.bounded; // scripted or player-choice loops
}
} // namespace

int replayDialogs(int argc, char **argv)
{
    const bool hasEffects = argc == 16 && std::string_view(argv[14]) == "--effects";
    const bool restored = (argc == 14 || hasEffects) && std::string_view(argv[11]) == "--objects";
    if (argc < 11 || (argc > 12 && !restored)) {
        std::fprintf(stderr, "usage: dao_dialog_replay PRIVATE.dvc PRIVATE.dvs PRIVATE.dvp PRIVATE.dvg "
                     "PRIVATE.dvi PRIVATE.dvm PRIVATE.dva AREAS SINGLE.tlk CORE.tlk "
                     "[AREA_RESOURCE | --objects PRIVATE.dvo INDEX [--effects PRIVATE.dve]]\n");
        return 2;
    }
    DialogBank dialogs(argv[1]);
    ScriptBank bank(argv[2]);
    auto plots = Plots::decode(read(argv[3]));
    Worksheets tables(argv[4]);
    auto actors = Replay::decode(read(argv[5]));
    auto module = Module::decode(read(argv[6]));
    auto rules = Interactions::decode(read(argv[7]));
    TalkTables talk;
    talk.add(argv[9]);
    talk.add(argv[10]);
    Index index;
    for (auto &name : rules.areas) index.add(world::Area::read(argv[8], name));
    check(!actors.saves.empty(), "No saved actor table");
    unsigned slot = 0;
    std::optional<SavedObjects> objects;
    std::optional<ActiveEffects> effects;
    std::string restoredArea;
    if (restored) {
        const std::string_view argument(argv[13]);
        const auto end = argument.data()+argument.size();
        const auto parsed = std::from_chars(argument.data(),end,slot);
        check(parsed.ec == std::errc{} && parsed.ptr == end &&
              slot < actors.saves.size() && slot < plots.saves.size(), "Invalid saved snapshot index");
        objects = SavedObjects::read(argv[12],slot);
        if (hasEffects) effects = ActiveEffects::read(argv[15],slot);
        restoredArea = index.find(objects->areaTag);
        check(!restoredArea.empty(), "Unknown saved area");
    }
    auto &save = actors.saves.at(slot);
    auto base = prepare(save, index);
    base.module = module.instantiate(base.module.id);
    base.worksheets = &tables;
    const PropertyState statistics(tables);
    base.statistics = &statistics;
    base.plots = &plots;
    base.bank = &bank;
    base.dialog = [&](const std::string &name) { return dialogs.load(name); };
    base.localized = [&](unsigned id) { return talk.find(id).value_or(""); };
    base.readSetting = [](auto, auto) { return std::string{}; };
    base.hasCutscene = [&](std::string_view name) { return module.cutscenes.count(key(name)) != 0; };
    Totals total;
    unsigned unassigned{}, inactive{}, dead{};
    for (auto &name : rules.areas) {
        if (argc == 12 && name != argv[11]) continue;
        if (objects && name != restoredArea) continue;
        auto area = world::Area::read(argv[8], name);
        const auto matches = objects ? objects->match(area) : std::vector<unsigned>{};
        const auto partyIds = objects ? objects->partyPlacements(area, save, matches) : std::vector<unsigned>{};
        for (auto &entry : area.behaviors) {
            auto ref = area.text(entry.conversation);
            if (ref.empty()) continue;
            if (objects && partyIds.at(entry.index) != ~0u) {
                const auto *actor = save.findActor(partyIds[entry.index]);
                check(actor, "Missing party dialogue owner");
                if (!actor->active) { ++inactive; continue; }
                const auto hp = statistics.get(base, {}, actor->id, ScriptConst::PROPERTY_DEPLETABLE_HEALTH,
                                                ScriptConst::PROPERTY_VALUE_CURRENT);
                if (hp < 1) { ++dead; continue; }
            } else if (objects) {
                if (matches.at(entry.index) == ~0u) { ++unassigned; continue; }
                const auto &saved = objects->objects.at(matches.at(entry.index));
                if (!saved.active.value_or(area.objects.at(entry.index).active != 0)) { ++inactive; continue; }
                if (saved.type == ScriptConst::OBJECT_TYPE_CREATURE && saved.health && *saved.health < 1) {
                    ++dead;
                    continue;
                }
            }
            ++total.owners;
            total.active += restored || area.objects.at(entry.index).active != 0;
            auto graph = dialogs.load(std::string(ref));
            if (!graph) { ++total.missing; continue; }
            for (unsigned snapshot : {~0u, slot}) {
                if ((snapshot == ~0u && restored) || (snapshot == 0 && plots.saves.empty())) continue;
                for (bool last : {false, true}) {
                    auto context = base;
                    context.plotSnapshot = snapshot;
                    Scene scene;
                    scene.load(context, area, module, save, objects ? &*objects : nullptr,
                               effects ? &*effects : nullptr);
                    walk(total, rules.scripts, talk, context, scene, scene.ids.at(entry.index), graph, last, save);
                }
            }
        }
    }
    std::printf("dialog_owners=%u active=%u missing=%u walks=%u ended=%u unavailable=%u bounded=%u "
                "lines=%u with_text=%u responses=%u missing_text=%u check=%08x\n",
                total.owners, total.active, total.missing, total.walks, total.ended, total.unavailable,
                total.bounded, total.lines, total.visible, total.options, total.missingText, total.digest);
    std::printf("instructions=%u scripts=%u plot_reads=%u plot_scripts=%u plot_writes=%u "
                "seen=%u actor_switches=%u deferred_signals=%u\n", total.instructions, total.scriptCount,
                total.plotReads, total.plotScripts, total.plotWrites, total.persistent, total.actorSwitches,
                total.signals);
    std::printf("random_words=%u inventory_turns=%u stores_requested=%u\n",
                total.randomWords,total.inventoryTurns,total.stores);
    for (auto &[failure, count] : total.blocked) std::printf("blocked=%u %s\n", count, failure.c_str());
    if (restored) {
        std::printf("snapshot=%u unmatched=%u inactive=%u dead=%u\n", slot,unassigned,inactive,dead);
        check(total.owners + unassigned + inactive + dead > 0, "No dialogue assignments in saved area");
    } else {
        check(total.owners && total.walks, "No assigned dialogue graph found");
        check(total.visible != 0, "No localized dialogue lines reached");
    }
    return 0;
}
} // namespace dao::vita::campaign::replay

int main(int argc, char **argv) try
{
    return dao::vita::campaign::replay::replayDialogs(argc, argv);
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
