#pragma once
#include "format.h"
#include "physics.h"
#include <array>

namespace dao::vita {
// Local exploration only. The path records actual accepted leader positions
// and is bounded, even when the companion has been ordered to wait.
class Follower {
public:
    struct Update {
        float travelled = 0;
        unsigned moves = 0, blocked = 0;
    };
    void reset(const Physics &world, const PartyMember &record, float leaderRadius, float leaderYaw,
               bool waypointArrival = false);
    Update tick(const Physics &world);
    void toggle() { hold = !hold; }
    bool waiting() const { return hold; }
    Vec3 feet() const { return position; }
    float yaw() const { return facing; }

private:
    void remember(const Physics &world);
    struct TrailPoint { Vec3 leader{}, goal{}; };
    static constexpr unsigned capacity = 96;
    std::array<TrailPoint,capacity> trail{};
    unsigned start = 0, count = 0;
    Vec3 position{}, side{};
    port::physics::Capsule capsule{};
    float facing = 0, separation = 0;
    bool hold = false, following = false;
};
} // namespace dao::vita
