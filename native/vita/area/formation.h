#pragma once

#include "format.h"
#include <Port/PhysicsSettings.h>
#include <algorithm>
#include <cmath>

namespace dao::vita {
// For a new waypoint, carry the companion's side and facing relative to
// the saved leader. Ignore the old level's elevation and bound the gap
// to a following distance. The runtime still resolves the support plane.
template<class Guest>
void placeFollower(const Header &leader, float oldX, float oldY, float oldYaw, Guest &guest)
{
    namespace physics = port::physics;
    const float separation = std::max(leader.radius,physics::partyMinRadius) +
                             std::max(guest.radius,physics::partyMinRadius);
    const float dx = guest.spawn[0]-oldX, dy = guest.spawn[1]-oldY;
    const float distance = std::hypot(dx,dy);
    const float space = separation + 2*physics::controllerSkin;
    const float gap = std::clamp(distance,space,separation+.65f);
    const float angle = leader.yaw - oldYaw;
    const float c = std::cos(angle), s = std::sin(angle);
    if (distance > .001f) {
        guest.spawn[0] = leader.spawn[0] + (c*dx+s*dy)*(gap/distance);
        guest.spawn[1] = leader.spawn[1] + (c*dy-s*dx)*(gap/distance);
    } else {
        guest.spawn[0] = leader.spawn[0] + std::cos(leader.yaw)*gap;
        guest.spawn[1] = leader.spawn[1] - std::sin(leader.yaw)*gap;
    }
    guest.spawn[2] = leader.spawn[2];
    guest.yaw += angle;
}
} // namespace dao::vita
