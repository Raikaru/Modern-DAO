#pragma once
#include "inventory.h"

namespace dao::vita::campaign {
// The body bag is a proxy for a dead creature's inventory until decay.
// A move which merged into a stack reports the surviving party item.
// Copper has no surviving object. A partial merge leaves the source ID
// in its original slot with the unclaimed quantity.
struct LootMove {
    unsigned source, destination;
    int remainder;
    std::string tag;
};
struct LootResult {
    std::vector<LootMove> moves;
    int copper{};
    bool full{}, unsupported{};
    bool depleted() const { return !full && !unsupported; }
    bool changed() const { return copper != 0 || !moves.empty(); }
};

// The source may be an area template inventory or the party's own DVO.
// Validate the entire move before publishing inventory and money changes.
LootResult takeDrops(Inventory &source,unsigned owner,Inventory &party,
                     std::optional<int> &balance,std::size_t eventCapacity);
} // namespace dao::vita::campaign
