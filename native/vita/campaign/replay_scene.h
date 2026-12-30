#pragma once

#include "campaign/module.h"
#include "campaign/interaction.h"
#include "campaign/search.h"
#include "campaign/saved_objects.h"
#include "campaign/party.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>

namespace dao::vita::campaign::replay {
inline void check(bool value, const char *why)
{
    if (!value) throw std::runtime_error(why);
}
inline world::Bytes read(const char *path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    check(size > 0 && size <= (8 << 20), "Invalid pack size");
    world::Bytes bytes(static_cast<std::size_t>(size));
    check(bool(input.seekg(0).read(reinterpret_cast<char *>(bytes.data()), size)), "Incomplete pack");
    return bytes;
}
inline std::string key(std::string_view value)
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

inline AreaContext prepare(const Snapshot &save, const Index &index)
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
    context.worldSeconds = 0;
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
    void restore(const Object &row, int type, bool active, bool named)
    {
        check(reserved.insert(row.id).second, "Saved ID collision");
        auto &entry = objects[row.id];
        entry.id = row.id;
        entry.tag = row.tag;
        entry.type = type;
        entry.active = active;
        if (named) names.add(row.tag, row.id);
    }
    void bind(const Module &module, AreaContext &context, const SavedObjects *saved = nullptr)
    {
        reserved = {context.area.id, context.module.id};
        for (auto &member : context.party) reserved.insert(member.id);
        if (context.pool) for (auto &member : *context.pool) reserved.insert(member.id);
        if (saved) {
            travel = saved->restoreTravel(module, names);
            for (auto &map : saved->maps) {
                restore(map, ScriptConst::OBJECT_TYPE_MAP, true, false);
                for (auto &pin : map.pins) restore(pin, ScriptConst::OBJECT_TYPE_MAPPATCH, true, false);
            }
        } else for (auto &map : module.maps) {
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
                if (saved) saved->overlayLocals(member.id, entry.locals);
            }
        } else for (auto &member : context.party) names.add(member.tag, member.id);
        context.byTag = [this](std::string_view tag, int i) { return names.find(tag, i); };
        context.lookupObject = [this](unsigned id) -> const ScriptObject * {
            const auto it = objects.find(id);
            return it != objects.end() ? &it->second : nullptr;
        };
    }
};

struct Scene {
    ReplayScene registry;
    Teams teams;
    std::optional<PropertyState> templateStats;
    std::map<unsigned, world::Point> positions;
    std::map<unsigned, ScriptVector> directions;
    std::map<unsigned, GroupMember> groups;
    std::map<unsigned, bool> interactive;
    std::map<unsigned, unsigned> appearances;
    std::map<unsigned, bool> alive;
    std::map<unsigned, Actor> traits;
    std::map<unsigned, std::string> conversations;
    std::vector<unsigned> ids;

    void load(AreaContext &context, const world::Area &area, const Module &module, const Snapshot &save,
              const SavedObjects *saved = nullptr, const ActiveEffects *effects = nullptr)
    {
        bindInstance(context.area, area, area.objects.front());
        if (module.packages) context.packages = &*module.packages;
        if (module.chunkLayouts.count(area.text(area.layout))) {
            context.roomsVisible = [this](unsigned first, unsigned second) {
                return positions.count(first) && positions.count(second);
            };
        }
        std::vector<unsigned> matches, partyIds;
        if (saved) {
            check(save.areaId == saved->area && save.moduleId == saved->module &&
                  world::equal(save.area, saved->areaTag), "Mismatched actor and area saves");
            context.module.id = saved->module;
            context.area.id = saved->area;
            saved->overlayLocals(context.module.id, context.module.locals);
            saved->overlayLocals(context.area.id, context.area.locals);
            matches = saved->match(area);
            partyIds = saved->partyPlacements(area, save, matches);
        }
        registry.bind(module, context, saved);
        if (saved && saved->inventory) {
            saved->inventory->validateParty(save);
            context.inventory = &*saved->inventory;
            for (const auto &[id,item] : context.inventory->items)
                registry.restore(item, ScriptConst::OBJECT_TYPE_ITEM, true, true);
        }
        if (saved && !saved->needsAreaAbilityTriggers())
            context.areaAbilities = [](unsigned) { return std::vector<int>{}; };
        if (saved) for (const auto &row : saved->objects) {
            registry.restore(row, row.type, row.active.value_or(true), true);
            saved->overlayLocals(row.id, registry.objects.at(row.id).locals);
            if (row.position) positions[row.id] = *row.position;
            if (row.orientation) directions[row.id] = ScriptLocation::rotated(saved->area,{},*row.orientation).orientation;
            if (row.health) alive[row.id] = *row.health >= 1;
            if (row.interactive) interactive[row.id] = *row.interactive;
            if (row.group) groups[row.id].group = *row.group;
            teams.add(row.id, unsigned(row.type), row.team.value_or(-1));
        }
        if (save.pool && !save.area.empty() && world::equal(save.area, context.area.tag))
            for (const auto &actor : save.party) if (actor.position) {
                const auto &p = *actor.position;
                positions[actor.id] = {p[0],p[1],p[2]};
                teams.add(actor.id, ScriptConst::OBJECT_TYPE_CREATURE, actor.team.value_or(-1));
                for (const auto &field : actor.saved)
                    if (field.list == SavedStat::List::ordinary &&
                        field.id == ScriptConst::PROPERTY_DEPLETABLE_HEALTH && field.current)
                        alive[actor.id] = *field.current >= 1.f;
            }
        ids.resize(area.objects.size(), ~0u);
        for (std::size_t i = 1; i < area.objects.size(); ++i) {
            const auto *entry = area.behavior(unsigned(i));
            if (saved && matches[i] == ~0u) {
                if (partyIds[i] != ~0u) {
                    ids[i] = partyIds[i];
                    if (entry) conversations[partyIds[i]] = area.text(entry->conversation);
                }
                continue;
            }
            const auto *original = saved ? &saved->objects.at(matches[i]) : nullptr;
            const auto &row = area.objects[i];
            ScriptObject object;
            bindInstance(object, area, row);
            if (object.type == ScriptConst::OBJECT_TYPE_INVALID) continue;
            const auto id = original ? original->id : registry.add(object.tag, object.type, object.active);
            if (original) {
                object.active = original->active.value_or(object.active);
                saved->overlayLocals(id, object.locals);
            }
            ids[i] = id;
            object.id = id;
            registry.objects[id] = std::move(object);
            positions.emplace(id, row.feet);
            directions.emplace(id,ScriptLocation::placed(context.area.id,{},row.yaw).orientation);
            if (saved && context.statistics && row.type == world::Type::creature && entry) {
                const auto *npc = saved->findActor(id);
                // save_actor.h sets the optional conversation, even for
                // an empty dialogue name, only after opening this UTC.
                // An unresolvable template must stay uninitialized.
                if (npc && npc->saved.empty() && npc->conversation && !npc->resource.empty() &&
                    world::equal(npc->resource,area.text(row.resource))) {
                    if (!templateStats) templateStats = *context.statistics;
                    templateStats->useTemplate(id);
                    context.statistics = &*templateStats;
                    if (!original->health) {
                        const auto hp = context.statistics->get(context,{},id,
                            ScriptConst::PROPERTY_DEPLETABLE_HEALTH, ScriptConst::PROPERTY_VALUE_CURRENT);
                        alive[id] = hp >= 1.f;
                    }
                }
            }
            if (row.appearance != world::unknown) appearances[id] = row.appearance;
            if (row.interactive != world::unknown) interactive.emplace(id, row.interactive != 0);
            if (entry) conversations[id] = area.text(entry->conversation);
            if (!saved) teams.add(id, unsigned(registry.objects.at(id).type), entry ? int(entry->team) : -1);
            if (entry && entry->stealth != world::unknown) {
                traits[id].id = id;
                traits[id].stealth = int(entry->stealth);
            }
            if (entry && entry->race != world::unknown) {
                traits[id].id = id;
                traits[id].race = int(entry->race);
            }
            if (entry && entry->group != world::unknown) {
                const auto group = original ? original->group.value_or(entry->group) : entry->group;
                groups[id] = {group, entry->overrideSet != 0, entry->overrideValue != 0};
            }
        }
        bindParty(context, save, [&](unsigned id) {
            const auto it = groups.find(id);
            if (it == groups.end()) throw UnsupportedScript("Missing object group");
            return it->second;
        });
        context.teams = &teams;
        if (context.inventory)
            for (const auto &[id,holder] : context.inventory->holders)
                if (holder.orientation)
                    directions[id] = ScriptLocation::rotated(context.area.id,{},*holder.orientation).orientation;
        context.location = [this,areaId=context.area.id](unsigned id) -> std::optional<ScriptLocation> {
            auto it = positions.find(id);
            if (it == positions.end()) return std::nullopt;
            const auto &p = it->second;
            auto d = directions.find(id);
            if (d == directions.end()) return ScriptLocation{areaId,{p.x,p.y,p.z},{},false};
            return ScriptLocation{areaId,{p.x,p.y,p.z},d->second};
        };
        if (effects) {
            check(saved && saved->module == effects->module && saved->area == effects->area,
                  "Mismatched object and effect saves");
            context.effects = effects;
            context.nextEffectId = effects->nextId;
            context.effectOwners = [this, areaId = effects->area](unsigned creator) {
                std::vector<unsigned> members;
                if (creator != areaId && !positions.count(creator)) return members;
                for (const auto &[id, p] : positions) members.push_back(id);
                // CCArea maintains objectIds in X order. A replay keeps
                // ID order on ties because the save omits insertion history.
                std::stable_sort(members.begin(), members.end(), [this](unsigned a, unsigned b) {
                    return positions.at(a).x < positions.at(b).x;
                });
                members.push_back(areaId);
                return members;
            };
        }
        context.savedActor = [this, &save, saved](unsigned id) -> const Actor * {
            if (const auto *found = save.findActor(id)) return found;
            if (saved) if (const auto *found = saved->findActor(id)) return found;
            const auto it = traits.find(id);
            return it == traits.end() ? nullptr : &it->second;
        };
        context.immortal = [lookup = context.savedActor](unsigned id) -> std::optional<bool> {
            if (auto *actor = lookup(id)) return actor->immortal;
            return {};
        };
        context.defaultDialog = [this, lookup = context.savedActor](unsigned id) {
            if (auto it = conversations.find(id); it != conversations.end()) return it->second;
            if (auto *actor = lookup(id); actor && actor->conversation) return *actor->conversation;
            throw UnsupportedScript("Missing object dialogue reference");
        };
        context.appearance = [this, lookup = context.savedActor](unsigned id) {
            if (auto *actor = lookup(id); actor && actor->appearance) return *actor->appearance;
            auto it = appearances.find(id);
            if (it == appearances.end()) throw UnsupportedScript("Missing actor appearance");
            return it->second;
        };
        if (saved) {
            auto lookup = context.savedActor;
            context.hasAbility = [lookup](unsigned id, int ability) {
                auto *actor = lookup(id);
                if (!actor || actor->saved.empty()) throw UnsupportedScript("Missing saved abilities");
                return std::find(actor->abilities.begin(),actor->abilities.end(),ability) != actor->abilities.end();
            };
            context.modalActive = [lookup](unsigned id, int ability) {
                auto *actor = lookup(id);
                if (!actor || !actor->activeModals) throw UnsupportedScript("Missing saved modals");
                auto &active = *actor->activeModals;
                return std::find(active.begin(),active.end(),ability) != active.end();
            };
        }
        context.interactive = [this](unsigned id) {
            const auto it = interactive.find(id);
            if (it == interactive.end()) throw UnsupportedScript("Missing object interaction state");
            return it->second;
        };
        context.nearest = [this](const NearestQuery &q) {
            std::vector<SearchObject> candidates;
            for (auto &[id, p] : positions) {
                const auto &object = registry.objects.at(id);
                std::optional<bool> living;
                if (alive.count(id)) living = alive.at(id);
                candidates.push_back({id, unsigned(object.type), object.tag, p, object.active, living});
            }
            if (positions.count(q.source) || q.source == ~0u)
                return areaSearch(std::move(candidates), q);
            // Cross-area pool actors lack a placement. A uniquely tagged
            // ARE object is independent of source distance. Ambiguous
            // queries must wait for the live scene's coordinates.
            std::vector<unsigned> matches;
            for (auto &obj : candidates) {
                if (!(obj.types & q.types) || !world::equal(obj.tag, q.tag)) continue;
                if (q.tag.empty() || q.living || q.perceived || !matches.empty())
                    throw UnsupportedScript("Missing party location for ordered search");
                matches.push_back(obj.id);
            }
            return matches;
        };
    }

    // Only the ARE placements have positions in this replay. The script
    // actor table has no spawn coordinates for a party from another area.
    unsigned nearest(unsigned origin, std::string_view tag, bool includeInactive) const
    {
        const auto source = positions.find(origin);
        if (source == positions.end()) return ~0u;
        const auto &p = source->second;
        unsigned result = ~0u;
        float best{};
        for (auto &[id, point] : positions) {
            const auto &object = registry.objects.at(id);
            if ((!includeInactive && !object.active) || object.tag != tag) continue;
            const float x = point.x-p.x, y = point.y-p.y, z = point.z-p.z;
            const float d = std::sqrt(x*x + y*y + z*z);
            if (result == ~0u || d <= best) { result = id; best = d; }
        }
        return result;
    }
};
} // namespace dao::vita::campaign::replay
