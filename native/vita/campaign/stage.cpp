#include "stage.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dao::vita::campaign {
namespace {
using Mark = const world::Object *;
struct Marks {
    std::array<std::vector<Mark>, 3> sizes;
    std::vector<Mark> named;
    std::array<unsigned, 3> next{};

    void gather(const world::Area &area, PartyStage &result)
    {
        for (auto &obj : area.objects) {
            if (obj.type != world::Type::waypoint) continue;
            ++result.waypoints;
            const auto name = area.text(obj.tag);
            auto starts = [&](std::string_view prefix) { return world::equal(name.substr(0,prefix.size()), prefix); };
            if (starts("char_short")) sizes[0].push_back(&obj);
            else if (starts("char_med")) sizes[1].push_back(&obj);
            else if (starts("char_tall")) sizes[2].push_back(&obj);
            else if (starts("char_")) named.push_back(&obj);
        }
        for (auto &group : sizes)
            std::sort(group.begin(), group.end(), [&](Mark a, Mark b) { return area.text(a->tag) < area.text(b->tag); });
    }

    Mark choose(const world::Area &area, std::string_view tag, StageEntry &entry)
    {
        for (auto mark : named) if (world::equal(area.text(mark->tag).substr(5), tag)) {
            entry.named = true;
            return mark;
        }
        const unsigned size = entry.stature == 0 ? 0 : entry.stature == 2 ? 2 : 1;
        auto &index = next[size];
        return index < sizes[size].size() ? sizes[size][index++] : nullptr;
    }
};
} // namespace

PartyStage stageParty(const world::Area &area, const Worksheets &tables, std::string_view picker,
                      const std::vector<PoolMember> &pool, unsigned leader)
{
    PartyStage result;
    Marks marks;
    marks.gather(area, result);
    const int table = tables.named(picker);
    if (table < 0) throw UnsupportedScript("Missing party picker worksheet");
    // BuildEntries assigns party slots in pool order. The later spatial
    // ordering has no effect on these selections.
    for (auto &member : pool) {
        if (member.summoned) continue;
        const bool isLeader = member.id == leader;
        const bool locked = isLeader || member.followerState == ScriptConst::FOLLOWER_STATE_LOCKEDACTIVE;
        StageEntry entry{member.id, member.followerState, std::numeric_limits<int>::max(), 1, 0,
                         isLeader, locked};
        for (int row : tables.rowIds(table)) {
            if (tables.text(table, row, 0x88578372) != member.tag) continue;
            entry.row = row;
            entry.stature = int(tables.number(table, row, 0xf495ce71).value_or(1));
            entry.animation = tables.text(table, row, 0x70f463fa);
            entry.effect = int(tables.number(table, row, 0x9512145e).value_or(0));
            break;
        }
        if (locked || member.followerState == ScriptConst::FOLLOWER_STATE_ACTIVE) {
            if (result.chosen < result.selected.size()) {
                entry.slot = int(result.chosen);
                result.selected[result.chosen] = member.id;
            }
            ++result.chosen;
        }
        result.entries.push_back(std::move(entry));
    }
    std::stable_sort(result.entries.begin(), result.entries.end(), [](const StageEntry &a, const StageEntry &b) {
        return a.row < b.row;
    });
    for (auto &entry : result.entries) {
        const auto member = std::find_if(pool.begin(), pool.end(),
            [&](const PoolMember &m) { return m.id == entry.actor; });
        if (const auto mark = marks.choose(area, member->tag, entry)) {
            entry.feet = mark->feet;
            entry.yaw = mark->yaw;
            entry.placed = true;
        }
    }
    return result;
}

StageCamera PartyStage::camera(float aspectRatio) const
{
    if (!std::isfinite(aspectRatio) || aspectRatio <= 0) throw std::invalid_argument("Invalid camera aspect");
    // GameModePartyPicker::SetStageCamera. The portable area's yaw is
    // measured from +Y. Return a look-at point to keep projection API-neutral.
    world::Point center{};
    float x = 1, y = 0;
    for (auto &entry : entries) if (entry.leader) {
        center = entry.feet;
        if (!entry.placed) throw UnsupportedScript("Missing party leader stage mark");
        x = std::sin(entry.yaw);
        y = std::cos(entry.yaw);
        break;
    }
    const float distance = aspectRatio >= 1.6f ? 7.f : 7.75f;
    return {{center.x + distance*x - .5f*y, center.y + distance*y + .5f*x, center.z + 2.5f},
            {center.x, center.y, center.z + .75f}, 30.f};
}
} // namespace dao::vita::campaign
