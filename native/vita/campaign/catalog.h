#pragma once
#include "item.h"
#include <map>
#include <set>

namespace dao::vita::campaign {
struct Equipment {
    std::string resource, tag;
    std::vector<unsigned> restrictions;
};
struct Snapshot {
    // Hero first. Members retain the original unsigned object IDs.
    std::vector<Actor> party;
    // The complete ordered follower pool includes inactive members.
    // Item-only legacy packs do not contain this information.
    std::optional<std::vector<PoolMember>> pool;
    unsigned leader{~0u}, controlled{~0u};
    Hostility hostility;
    std::optional<std::set<unsigned>> seenLines;
    std::vector<Actor> reserve;
    std::optional<int> money;
    std::string area;
    unsigned moduleId{~0u}, areaId{~0u}, partyId{~0u};
    std::optional<int> autoLevelDefault;
    const Actor *findActor(unsigned id) const;
};
struct Catalog {
    std::map<unsigned, ItemScript> scripts;
    std::vector<Equipment> templates;

    // Only the property-script gate within CCCreature::ForScript_CanUseItem.
    // Requirements, slots, damage and reservations belong to the caller.
    Decision test(const Equipment &, unsigned itemId, const Actor &, const Actor &hero) const;
};
struct Replay {
    Catalog catalog;
    std::vector<Snapshot> saves;
    std::vector<std::uint8_t> encode() const;
    static Replay decode(const std::vector<std::uint8_t> &data);
};
} // namespace dao::vita::campaign
