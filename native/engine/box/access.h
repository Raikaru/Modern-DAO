#pragma once

#include "physics/world.h"

namespace Physics {
class PhysicsScene;
struct ShapeRef;
}

namespace dao::campaign {
collision::World &world(Physics::PhysicsScene &scene);
collision::ShapeInfo shapeOf(Physics::ShapeRef shape);
collision::Pose worldPose(const collision::Pose &parent, const collision::Pose &child);
} // namespace dao::campaign
