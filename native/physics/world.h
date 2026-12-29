#pragma once

#include "area.h"
#include <Port/PhysicsSettings.h>
#include <Port/Simulation.h>

#include <memory>
#include <optional>

namespace dao::collision {

struct Hit {
    Kind kind;
    Vec3 point, normal;
    float distance;
    std::int32_t objectId, roomId, soundMaterial;
    std::uint32_t mask;
};

struct RayLayers {
    std::uint32_t include;
    std::uint32_t exclude = 0;
    std::uint32_t groups = UINT32_MAX;
};

struct Motion {
    Vec3 center;
    Vec3 normal;
    bool side = false, ceiling = false, ground = false, retried = false;
};

struct BodyState {
    Vec3 position, velocity;
    bool asleep;
};

class World final : public port::simulation::Simulation {
public:
    explicit World(const Area &area);
    ~World() override;
    World(const World &) = delete;
    World &operator=(const World &) = delete;

    size_t shapeCount() const;
    std::optional<Hit> ray(Vec3 start, Vec3 displacement, bool creatureOnly = false) const;
    // DAO shape metadata is independent of the rigid-body contact groups.
    // Ignore a rejected near hit and continue to the next eligible surface.
    // Diagnostics can also request the hit before the box-edge correction.
    std::optional<Hit> campaignRay(Vec3 start, Vec3 displacement,
                                   std::optional<RayLayers> layers = std::nullopt,
                                   std::optional<Hit> *unadjusted = nullptr) const;
    Motion move(port::physics::Capsule capsule, Vec3 center, float dx, float dy) const;

    // The returned index belongs to this world and remains stable until
    // destruction. Dynamic mesh and compound actors are not supported.
    size_t spawn(const Shape &shape, Vec3 position, Vec3 velocity);
    BodyState state(size_t index) const;
    void configure(float step, int maxIterations, bool variable) override;
    void submit(float seconds) override;
    unsigned finish() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace dao::collision
