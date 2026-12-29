#pragma once
#include "world.h"

namespace dao::collision {
using DrawLine = void (*)(void *, Vec3, Vec3, unsigned);
void drawBounds(const World &, Vec3 origin, float range, DrawLine, void *context);
} // namespace dao::collision
