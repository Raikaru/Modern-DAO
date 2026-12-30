#include "saved_objects.h"
#include "catalog.h"
#include "Game/ScriptConstants.h"
#include "interaction.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
int savedType(world::Type type)
{
    // Reverb zones are stored alongside other trigger shapes even though
    // the area VM does not run enter/exit scripts on them.
    return type == world::Type::reverb ? ScriptConst::OBJECT_TYPE_TRIGGER : instanceType(type);
}
} // namespace

bool SavedObjects::needsAreaAbilityTriggers() const
{
    for (const auto &o : objects)
        if (o.type == ScriptConst::OBJECT_TYPE_AREAOFEFFECTOBJECT &&
            (!o.areaEffectAbility || *o.areaEffectAbility)) return true;
    return false;
}

const Actor *SavedObjects::findActor(unsigned id) const
{
    const auto it = actors.find(id);
    return it == actors.end() ? nullptr : &it->second;
}

void SavedObjects::overlayLocals(unsigned id, Locals &target) const
{
    const auto row = locals.find(id);
    if (row == locals.end()) return;
    const auto &state = row->second;
    for (const auto &[k,v] : state.integers) target.integers[k] = v;
    for (const auto &[k,v] : state.strings) target.strings[k] = v;
    for (const auto &[k,v] : state.resources) target.resources[k] = v;
    for (const auto &[k,v] : state.objects) target.objects[k] = v;
    for (const auto &[k,v] : state.reals) target.reals[k] = v;
}

std::vector<unsigned> SavedObjects::match(const world::Area &source) const
{
    if (source.objects.empty() || !world::equal(source.text(source.objects[0].tag), areaTag))
        throw std::runtime_error("Saved object area mismatch");
    // SAVE carries live IDs but the placement table has no stable object
    // IDs. Match only one-to-one pairs. Disambiguate repeated tags by the
    // exact authored position, never by pairing each row with its nearest
    // neighbour. An NPC can move or a script can spawn a new instance.
    std::vector<unsigned> matched(source.objects.size(), ~0u);
    std::vector<bool> used(objects.size());
    std::map<int, std::vector<unsigned>> byType;
    for (unsigned i = 0; i < objects.size(); ++i) byType[objects[i].type].push_back(i);
    for (const bool samePosition : {true, false}) {
        std::vector<unsigned> counts(objects.size());
        std::vector<unsigned> candidates(source.objects.size(), ~0u);
        for (std::size_t i = 1; i < source.objects.size(); ++i) {
            if (matched[i] != ~0u) continue;
            const auto &row = source.objects[i];
            const auto tag = source.text(row.tag);
            const auto resource = source.text(row.resource);
            const int type = savedType(row.type);
            if (type == 0) continue;
            unsigned count = 0;
            for (auto j : byType[type]) {
                if (used[j]) continue;
                const auto &saved = objects[j];
                if (tag != saved.tag) continue;
                if (!saved.resource.empty() && !resource.empty() && !world::equal(saved.resource, resource)) continue;
                if (samePosition) {
                    const auto &p = saved.position;
                    if (!p || p->x != row.feet.x || p->y != row.feet.y || p->z != row.feet.z) continue;
                } else if (tag.empty()) continue;
                ++counts[j];
                ++count;
                candidates[i] = j;
            }
            if (count != 1) candidates[i] = ~0u;
        }
        for (std::size_t i = 1; i < candidates.size(); ++i) {
            const unsigned j = candidates[i];
            if (j != ~0u && counts[j] == 1) {
                matched[i] = j;
                used[j] = true;
            }
        }
    }
    return matched;
}

std::vector<unsigned> SavedObjects::partyPlacements(const world::Area &source, const Snapshot &save,
                                                   const std::vector<unsigned> &matches) const
{
    if (matches.size() != source.objects.size() || save.areaId != area || save.moduleId != module ||
        !world::equal(save.area, areaTag)) throw std::runtime_error("Mismatched party and area indexes");
    std::vector<unsigned> result(matches.size(), ~0u);
    std::map<unsigned, unsigned> counts;
    for (std::size_t i = 1; i < source.objects.size(); ++i) {
        const auto &placement = source.objects[i];
        if (placement.type != world::Type::creature || matches[i] != ~0u) continue;
        const auto tag = source.text(placement.tag);
        if (tag.empty()) continue;
        unsigned candidates = 0;
        for (auto *list : {&save.party,&save.reserve}) for (auto &actor : *list) {
            if (actor.tag != tag || actor.resource.empty() ||
                !world::equal(actor.resource,source.text(placement.resource))) continue;
            ++counts[actor.id];
            ++candidates;
            result[i] = actor.id;
        }
        if (candidates != 1) result[i] = ~0u;
    }
    for (auto &id : result) if (id != ~0u && counts.at(id) != 1) id = ~0u;
    return result;
}

void SavedObjects::applyPlacements(world::Area &target, const std::vector<unsigned> &matches) const
{
    if (matches.size() != target.objects.size() || matches.empty() || matches.front() != ~0u ||
        !world::equal(target.text(target.objects[0].tag), areaTag))
        throw std::runtime_error("Invalid saved placement index");
    std::set<unsigned> used;
    for (std::size_t i = 1; i < matches.size(); ++i) {
        const auto index = matches[i];
        if (index == ~0u) continue;
        auto &row = target.objects[i];
        const auto &saved = objects.at(index);
        if (savedType(row.type) != saved.type || target.text(row.tag) != saved.tag ||
            !used.insert(index).second)
            throw std::runtime_error("Invalid saved placement mapping");
        if (saved.position) row.feet = *saved.position;
        if (saved.orientation) {
            const auto &q = *saved.orientation;
            if (q[2] != 0 || q[3] != 0) row.yaw = -2*std::atan2(q[2],q[3]);
        }
        if (saved.active) row.active = *saved.active;
        if (saved.interactive) row.interactive = *saved.interactive;
        if (saved.state) row.state = unsigned(*saved.state);
        if (saved.plot) row.plot = *saved.plot;
        if (!saved.script.empty() && saved.script != target.text(row.script)) {
            if (!world::resourceName(saved.script) || target.strings.size() + saved.script.size()+1 > (8u << 20))
                throw std::runtime_error("Invalid saved event override");
            row.script = unsigned(target.strings.size());
            target.strings.insert(target.strings.end(),saved.script.begin(),saved.script.end());
            target.strings.push_back(0);
        }
    }
    for (auto &entry : target.behaviors) {
        const auto index = matches.at(entry.index);
        if (index == ~0u) continue;
        const auto &saved = objects.at(index);
        if (saved.group) entry.group = *saved.group;
        if (saved.team) entry.team = unsigned(*saved.team);
        if (saved.stealth) entry.stealth = unsigned(*saved.stealth);
        if (saved.plotGiver) entry.plotGiver = *saved.plotGiver;
    }
}

TravelState SavedObjects::restoreTravel(const Module &source, NamedObjects &names) const
{
    // WorldMap and MapObject load by tag. Saves can place the same map
    // at different offsets. Copy the caller's directory before registering
    // anything, so an inconsistent snapshot never leaves a partial index.
    NamedObjects index = names;
    TravelState result;
    if (source.maps.size() != maps.size()) throw std::runtime_error("Saved map count mismatch");
    for (const auto &map : source.maps) {
        const auto found = std::find_if(maps.begin(), maps.end(),
                                         [&](const auto &m) { return m.tag == map.tag; });
        if (found == maps.end() || found->pins.size() != map.pins.size())
            throw std::runtime_error("Missing saved map or pin list");
        const auto &record = *found;
        index.add(map.tag, record.id);
        if (record.tag == primary) result.primary = record.id;
        if (record.tag == secondary) result.secondary = record.id;
        std::vector<unsigned> ids;
        for (const auto &pin : map.pins) {
            const auto row = std::find_if(record.pins.begin(), record.pins.end(),
                                          [&](const auto &p) { return p.tag == pin.tag; });
            if (row == record.pins.end()) throw std::runtime_error("Missing saved pin");
            ids.push_back(row->id);
            index.add(pin.tag, row->id);
        }
        result.add(map, record.id, ids);
        for (const auto &row : record.pins) {
            auto &pin = result.locations.at(row.id);
            pin.state = row.state;
            pin.lastState = row.lastState;
            pin.recent = row.recent;
            pin.activatedOnce = row.activatedOnce;
        }
        // SetPlayerLocationByArea uses the first exact area tag.
        for (auto id : ids) if (result.locations.at(id).area == record.playerArea) {
            result.maps.at(record.id).player = id;
            break;
        }
    }
    result.gui = int(gui);
    names = std::move(index);
    return result;
}
} // namespace dao::vita::campaign
