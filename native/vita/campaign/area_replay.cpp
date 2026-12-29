#include "campaign/interaction.h"
#include "campaign/catalog.h"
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
    for (const auto &member : save.party) {
        used.insert(member.id);
        context.party.push_back({member.id, member.tag});
    }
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
    context.hero = context.controlled = context.leader = save.party.front().id;
    context.selected.push_back(context.hero);
    context.modalActive = [&save](unsigned actor, int ability) {
        for (const auto &member : save.party) if (member.id == actor && member.activeModals) {
            const auto &active = *member.activeModals;
            return std::find(active.begin(), active.end(), ability) != active.end();
        }
        throw std::runtime_error("Missing active abilities in actor snapshot");
    };
    context.property = [&save](unsigned actor, int id, int mode) -> float {
        for (const auto &member : save.party) if (member.id == actor)
            for (const auto &prop : member.properties) if (prop.id == id) {
                switch (mode) {
                case ScriptConst::PROPERTY_VALUE_TOTAL: return prop.total;
                case ScriptConst::PROPERTY_VALUE_BASE: return prop.base;
                case ScriptConst::PROPERTY_VALUE_MODIFIER: return prop.modifier;
                case ScriptConst::PROPERTY_VALUE_CURRENT: return prop.current;
                }
            }
        throw std::runtime_error("Missing property in actor snapshot");
    };
    // CCModule checks area membership. Separately test waypoint resolution
    // before a caller would be allowed to move the player.
    context.canEnter = [&index](const Transition &t) { return !index.find(t.area).empty(); };
    context.random = {0}; // deterministic input, separate from the user's saved RNG state
    return context;
}

struct Totals {
    unsigned links{}, unavailable{}, executed{}, scripted{}, passed{}, resolved{}, custom{}, attacks{}, queued{};
    unsigned inactive{}, rejected{}, side{}, hints{}, instructions{}, commands{}, multiple{};
    unsigned digest{2166136261u};
    std::map<std::string, unsigned> errors;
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
    }
};

void test(const Interactions &rules, const world::Area &area, const world::Object &object,
          const AreaContext &context, const Index &index, Totals &total)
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
    if (argc < 4 || argc > 5) {
        std::fprintf(stderr, "usage: dao_interaction_replay PRIVATE.dva AREAS PRIVATE.dvi [AREA_RESOURCE]\n");
        return 2;
    }
    const auto bytes = read(argv[1]);
    const auto rules = Interactions::decode(bytes);
    check(rules.encode() == bytes, "Interaction pack encoding mismatch");
    const auto actors = Replay::decode(read(argv[3]));
    Index index;
    for (const auto &name : rules.areas) index.add(world::Area::read(argv[2], name));
    const auto context = prepare(actors.saves.front(), index);
    Totals total;
    for (const auto &name : rules.areas) {
        if (argc == 5 && name != argv[4]) continue;
        const auto area = world::Area::read(argv[2], name);
        for (auto &obj : area.objects) test(rules, area, obj, context, index, total);
    }
    total.report();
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
