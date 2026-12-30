#pragma once
#include "format.h"
#include "physics.h"
#include <array>

namespace dao::vita {
bool capsulesOverlap(Vec3 a, port::physics::Capsule ca, Vec3 b, port::physics::Capsule cb);

// Local exploration only. The path records actual accepted leader positions
// and is bounded, even when the companion has been ordered to wait.
class Follower {
public:
    struct Update {
        float travelled = 0;
        unsigned moves = 0, blocked = 0;
        bool run = false;
    };
    struct Neighbors {
        const Follower *actors;
        unsigned count;
        const Follower *overlap(Vec3 point, port::physics::Capsule cap,
                                const Follower *self = nullptr) const;
    };
    void reset(const Physics &world, const PartyMember &record, float leaderRadius, float leaderYaw,
               bool waypointArrival = false, Neighbors placed = {}, bool keepFeet = false,
               collision::BodyId self = collision::noBody);
    Update tick(const Physics &world, Neighbors party = {});
    void toggle() { hold = !hold; }
    bool waiting() const { return hold; }
    Vec3 feet() const { return position; }
    float yaw() const { return facing; }
    void face(float radians) { facing = radians; }

private:
    friend class Scene;
    struct Command {
        Vec3 origin;
        float yaw;
        Update result;
    };
    std::optional<Command> command;
    void applyStep(const PlayerStep &step, bool run);
    void remember(const Physics &world, collision::BodyId self = collision::noBody);
    struct TrailPoint { Vec3 leader{}, goal{}; };
    static constexpr unsigned capacity = 96;
    std::array<TrailPoint,capacity> trail{};
    unsigned start = 0, count = 0;
    Vec3 position{}, side{};
    port::physics::Capsule capsule{};
    float facing = 0, separation = 0;
    bool hold = false, following = false, centerTrack = false;
};
} // namespace dao::vita
