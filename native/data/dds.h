#pragma once

#include "resources.h"
#include "renderer.h"

namespace dao::data {

// Decode one level into RGBA8. Archive data stays local. Alpha can represent
// transparency, gloss or another material channel, so the caller chooses.
gfx::Image decodeDds(View data, bool keepAlpha, Word maxDimension = 2048);
// Prefer the file's original BC blocks and mip chain on compatible GPUs.
// The portable path expands the top requested level and downsamples it.
gfx::Image textureDds(View data, bool keepAlpha, bool allowBC, Word maxDimension = 2048);

} // namespace dao::data
