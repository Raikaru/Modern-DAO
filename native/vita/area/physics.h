#pragma once

#include "physics/world.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace dao::vita {
using collision::Vec3;
namespace dpl { class NavigationGrid; }

enum class Workload { motion, mixed };

struct PlayerStep {
    Vec3 feet{}, normal{};
    bool accepted = false, ground = false, side = false, ceiling = false, retried = false;
};

struct TickTime {
    std::uint64_t totalUs = 0, movementUs = 0, raysUs = 0, bodiesUs = 0, clothUs = 0;
};

struct PhysicsReport {
    std::vector<TickTime> ticks;
    unsigned controllers = 0, bodies = 0, particles = 0;
    unsigned moves = 0, grounded = 0, blocked = 0, sides = 0, ceilings = 0, retries = 0;
    unsigned rays = 0, rayHits = 0, contacts = 0, triggers = 0;
    unsigned finiteTicks = 0, correctTicks = 0;
    // Quantized movement and ray results, excluding timings and free-body trajectories.
    std::uint32_t digest = 0;
    bool cancelled = false;
    bool passed() const;
};

class Physics {
public:
    using Clock = std::uint64_t (*)(); // monotonic microseconds
    using Cancel = std::function<bool()>; // polled between ticks

    // All input storage may be released after construction. Invalid data throws.
    Physics(const void *data, std::size_t size);
    explicit Physics(const collision::Area &area);
    std::size_t actorCount() const { return actors; }
    std::size_t shapeCount() const;
    const collision::World &world() const { return *scene; }

    // The player and terrain queries use world-space feet, Z up.
    std::optional<collision::Hit> ray(Vec3 start, Vec3 displacement, std::uint32_t mask = ~0u,
                                      collision::BodyId self = collision::noBody) const;
    std::optional<collision::Hit> terrain(Vec3 feet, float above = 1.5f, float below = 6.f) const;
    bool spawn(Vec3 feet, float height = 1.6f, float appearanceRadius = .35f);
    bool snap(Vec3 feet);
    bool spawned() const { return placed; }
    Vec3 feet() const { return position; }
    PlayerStep move(float dx, float dy);
    // Secondary actors share the same immutable scene and traversal rules.
    std::optional<Vec3> standAt(Vec3 feet, const port::physics::Capsule &cap,
                                collision::BodyId self = collision::noBody) const;
    // Staging only. A stationary campaign actor obstructed by static world
    // collision may need CCCreature's snap-to-ground safe location search.
    std::optional<Vec3> placeResident(Vec3 feet, const port::physics::Capsule &cap,
                                      const dpl::NavigationGrid &grid) const;
    // Script placement queries check the static world here. The caller
    // supplies dynamic occupancy for its pending actor and door state.
    std::optional<Vec3> safePosition(Vec3 feet, const port::physics::Capsule &cap,
                                     const dpl::NavigationGrid &grid, bool prone,
                                     const std::function<bool(Vec3)> &available) const;
    PlayerStep stepFrom(Vec3 feet, const port::physics::Capsule &cap, float dx, float dy,
                        collision::BodyId self = collision::noBody) const;
    // Keep the same NPC body for movement sweeps and look-at queries
    // throughout its lifetime, including while it changes position.
    collision::BodyId addResident(Vec3 feet, const port::physics::Capsule &cap, bool active = true);
    void positionResident(collision::BodyId body, Vec3 feet, const port::physics::Capsule &cap);
    collision::BodyId addDoor(const collision::Actor &actor);
    void setPlacementActive(collision::BodyId body, bool active);

    // A benchmark starts at the current spawn and leaves the player unchanged.
    // Supported counts are 1, 4, 16, 32 and 64. One tick advances 1/30 second.
    PhysicsReport run(Workload mode, unsigned controllers, unsigned ticks, Clock clock, Cancel cancel = nullptr);

private:
    std::unique_ptr<collision::World> scene;
    std::size_t actors = 0;
    port::physics::Capsule capsule{};
    Vec3 position{};
    bool placed = false;
};
} // namespace dao::vita
