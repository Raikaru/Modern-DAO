#pragma once

#include "pack.h"
#include "../world/area.h"
#include <algorithm>
#include <stdexcept>

namespace dao::vita::convert {
// Placements that share a creature template can share an animation rig.
// Resolve requests before sorting by distance or selecting a representative.
struct ActorClips {
    bool paired = false;
    std::set<std::string> names;

    void apply(MotionRequest &request) const
    {
        if (!request.combat) return; // A permanently dead model keeps its held pose.
        request.paired |= paired;
        for (const auto &name : names)
            if (std::find(request.names.begin(),request.names.end(),name)==request.names.end())
                request.names.push_back(name);
    }
};

inline std::map<std::string,ActorClips> actorClips(const MotionRequest &request, const world::Area &area)
{
    std::map<std::string,ActorClips> result;
    if (request.actorRows.empty() && request.pairedActors.empty()) return result;
    std::map<Word,std::string> nodes;
    for (const auto &[name,row] : request.animationRows) nodes.emplace(row,name);
    std::size_t found = 0;
    for (const auto &o : area.objects) {
        if (o.type!=world::Type::creature || !o.resource) continue;
        const auto rows = request.actorRows.find(o.record);
        const bool paired = request.pairedActors.count(o.record)!=0;
        if (!paired && rows==request.actorRows.end()) continue;
        auto &clips = result[std::string(area.text(o.resource))];
        clips.paired |= paired;
        found += paired;
        if (rows==request.actorRows.end()) continue;
        ++found;
        for (const auto row : rows->second) {
            if (!nodes.count(row)) throw std::runtime_error("Unknown placed animation row");
            clips.names.insert(nodes.at(row));
        }
    }
    if (found!=request.actorRows.size()+request.pairedActors.size())
        throw std::runtime_error("Missing creature placement for animation");
    return result;
}

// Plot creatures can begin in the held prone pose and still receive a
// scripted death reaction. Keep its event mapping and the final loop.
inline MotionRequest placedMotions(const MotionRequest &request, bool prone, bool canWake)
{
    if (!prone) return request;
    MotionRequest result;
    if (request.combat) {
        if (canWake) {
            // The base palette holds dieloop. After the script removes
            // simulated death the same rig needs its ordinary idle,
            // locomotion, reactions and weapon-specific attacks.
            result = request;
            result.names.insert(result.names.end(),{"pause","walkf","runf"});
        } else {
            result.animationRows = request.animationRows;
            result.poseFps = request.poseFps;
        }
        result.names.insert(result.names.end(),{"die","dieloop"});
    }
    return result;
}

void areaActors(Pack &pack, const data::Installation &game, const std::string &resource,
                const std::vector<std::string> &companionTags, Word count, Word lod, Word maxSize, bool optional,
                bool includeInactive, Word extraInstances = 0, Word poseFps = 30);
} // namespace dao::vita::convert
