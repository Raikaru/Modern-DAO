#pragma once
#include "../format.h"

namespace dao::vita::skinning {
// Use validated pack inputs and pre-filled output vertices. Only positions
// and the three signed normal components change. No per-frame heap storage.
void apply(const Vertex *bind, const Skin *weights, Vertex *result, unsigned count,
           const Palette *pose, unsigned boneCount, bool neon);
} // namespace dao::vita::skinning
