#pragma once

#include "pack.h"

namespace dao::vita::convert {
void areaActors(Pack &pack, const data::Installation &game, const std::string &resource,
                const std::vector<std::string> &companionTags, Word count, Word lod, Word maxSize, bool optional,
                bool includeInactive, Word extraInstances = 0, Word poseFps = 30);
} // namespace dao::vita::convert
