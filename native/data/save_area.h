#pragma once

#include "resources.h"
#include <Game/ScriptConstants.h>
#include <Gff4/FieldIds.h>

namespace dao::data {

// CCCreature::LoadFromStruct promotes both active follower states even
// when the serialized scene object was inactive. A reserve follower may
// be present in the scene without belonging to the traveling party.
constexpr bool activeFollower(Word state)
{
    return state == ScriptConst::FOLLOWER_STATE_ACTIVE ||
           state == ScriptConst::FOLLOWER_STATE_LOCKEDACTIVE;
}

// CCModule writes the arrival tag separately from the list of visited areas.
// The first, last and most recently serialized records need not be active.
inline std::string activeArea(const Gff::Record &root)
{
    using namespace Gff4::FieldId;
    const auto areas = root.children(SavegameAreaList);
    std::string tag;
    if (root.has(SavegameCampaign)) {
        const auto placement = root.child(SavegameCampaign);
        if (placement.has(CampaignCIFEntryArea))
            tag = lower(placement.text(CampaignCIFEntryArea));
    }
    if (tag.empty() && areas.size() == 1)
        tag = lower(areas.front().text(Tag));
    if (tag.empty()) throw std::runtime_error("Missing active area tag");
    size_t matches = 0;
    for (const auto &area : areas)
        if (lower(area.text(Tag)) == tag) ++matches;
    if (matches != 1) throw std::runtime_error("Missing or ambiguous active area in save");
    return tag;
}
} // namespace dao::data
