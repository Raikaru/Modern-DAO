#pragma once
#include "Math/Vector3f.h"
#include "Physics/IPhysicsController.h"
#include "physics/bodies.h"

namespace Physics {

// Preserve the game's callback fields. A snapshot at the end also identifies
// the precise actor, shape, material and gameplay layers at contact time.
struct ControllerShapeHit {
    IPhysicsController *controller;
    Vector3f worldPos, worldNormal, dir;
    float length;
    dao::collision::ShapeInfo info;
};

struct ControllersHit {
    IPhysicsController *controller, *other;
    dao::collision::ShapeInfo info;
};

} // namespace Physics
