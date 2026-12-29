#pragma once

#include "pack.h"

namespace dao::vita::convert {
void areaActors(Pack &pack, const data::Installation &game, const std::string &resource,
                const std::string &companionTag, Word count, Word lod, Word maxSize, bool optional,
                bool includeInactive);
} // namespace dao::vita::convert
