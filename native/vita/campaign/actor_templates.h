#pragma once

#include "inventory.h"
#include <functional>

namespace dao::vita::world { class Area; }

namespace dao::vita::campaign {
// DVT has a private ID space. Reserve 0/1/2 for module, area, party.
// Placed actors use their area index plus three. Items follow the last
// placement. None of these file IDs enter a campaign event.
namespace placement {
constexpr unsigned localId(unsigned index) { return 3+index; }
Inventory emptyInventory();
std::vector<std::uint8_t> encode(const world::Area &area, const Inventory &source);
}

// Resolve placement indices to live IDs once on first entry. Skip any
// object already supplied by the save by returning ~0u. Cache the result
// with the area to preserve allocated item IDs and changes on re-entry.
Inventory templateInventory(const std::vector<std::uint8_t> &bytes, const world::Area &area,
                            unsigned module, unsigned areaId, unsigned partyId,
                            const std::function<unsigned(unsigned)> &objectId,
                            const std::function<unsigned()> &allocate);
} // namespace dao::vita::campaign
