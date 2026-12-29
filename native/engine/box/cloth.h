#pragma once

#include "physics/area.h"

namespace Physics {
class PhysicsScene;
class PhysicsCloth;
}

namespace dao::campaign {
// Advance after each rigid substep. Rendering and wind callbacks are
// delivered once per completed batch, just as in PhysicsScene::FetchResults.
void advanceCloth(Physics::PhysicsScene &scene, float dt, collision::Vec3 gravity);
void updateClothNodes(Physics::PhysicsScene &scene);
// Break the render-node link as soon as its owner queues a release.
void detachCloth(Physics::PhysicsCloth &cloth);
void clearCloth(Physics::PhysicsScene &scene);
} // namespace dao::campaign
