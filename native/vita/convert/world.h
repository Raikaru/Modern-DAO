#pragma once

#include "../world/area.h"
#include "data/resources.h"

namespace dao::vita::convert {
struct ImportCounts {
    unsigned missingTemplates=0, unhandledVariables=0, missingScripts=0;
};

// Convert a campaign ARE and its template-backed placements. Coordinates
// stay in game units. Resource names are identifiers, never host file paths.
world::Area importArea(const data::Installation &game, const std::string &resource,
                       ImportCounts &counts);
} // namespace dao::vita::convert
