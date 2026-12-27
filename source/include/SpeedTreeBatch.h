#pragma once
#include "Port/Vegetation.h"
#include <cstddef>

namespace GraphicsStructures { class SpeedTreeInstance; }

namespace dao_tree
{
// All fields stay in the x64 process. Only an object ID and level are sent
// for each visible model. The renderer keeps its original instance order.
using LodQuery = ::dao::port::vegetation::DetailRequest<GraphicsStructures::SpeedTreeInstance>;
void EvaluateLods(LodQuery *queries, std::size_t count);
} // namespace dao_tree
