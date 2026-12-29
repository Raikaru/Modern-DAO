#pragma once

#include "physics/area.h"

namespace dao::campaign {
constexpr size_t maxOpfSize = 16u << 20;

// The fallback .opf stores an XML collection inside the same PC envelope
// used by the optimized binary area. Invalid or unsupported input throws.
collision::Area decodeOpf(const void *payload, size_t length);
} // namespace dao::campaign
