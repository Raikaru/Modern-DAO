#pragma once

#include "pack.h"

namespace dao::vita::convert {
void addPlaceables(Pack &pack, const data::Installation &game, const std::string &resource, Word maxSize);
} // namespace dao::vita::convert
