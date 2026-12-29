#pragma once

#include "bodies.h"
#include <Port/PhysicsSettings.h>
#include <Port/Simulation.h>

#include <memory>
#include <optional>

namespace dao::collision {

namespace detail { struct QueryAccess; }

struct Hit {
    Kind kind;
    Vec3 point, normal;
    float distance;
    std::int32_t objectId, roomId, soundMaterial;
    std::uint32_t mask;
    ShapeInfo info{};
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

    // Collection mesh references are rebased into this world's mesh table.
    // The initial area's body IDs equal the actor indices in the collection.
    std::vector<BodyId> addArea(const Area &area);
    size_t addMesh(const Mesh &mesh);
    size_t addHull(const Mesh &mesh);
    BodyId createBody(const Actor &actor, const BodyOptions &options = {});
    BodyId spawn(const Shape &shape, Vec3 position, Vec3 velocity);
    void removeBody(BodyId id);
    bool hasBody(BodyId id) const;
    const Actor &actor(BodyId id) const;
    const ShapeInfo &shapeInfo(BodyId id, size_t shape) const;
    BodyState state(BodyId id) const;
    void setPose(BodyId id, const Pose &pose);
    void setKinematicTarget(BodyId id, const Pose &pose);
    void setVelocity(BodyId id, Vec3 linear, Vec3 angular = {});
    void impulse(BodyId id, Vec3 impulse, std::optional<Vec3> point = {});
    void angularImpulse(BodyId id, Vec3 impulse);
    void force(BodyId id, Vec3 force, std::optional<Vec3> point = {});
    void torque(BodyId id, Vec3 torque);
    void setAsleep(BodyId id, bool asleep);
    void setBodyType(BodyId id, BodyType type);
    void setEnabled(BodyId id, bool enabled);
    bool contains(BodyId id, size_t shapeIndex, Vec3 point, float radius = 0) const;
    // Replace only appended sensor shapes. Keep the initial shape set and mass.
    void setTriggers(BodyId id, const std::vector<Shape> &triggers);
    // Change a child's local pose and dimensions without losing its identity,
    // material, collision filters, or connections to other bodies.
    void setShapeGeometry(BodyId id, size_t shape, const Shape &geometry);
    void setShapeFilter(BodyId id, size_t shape, std::uint32_t group, std::uint32_t mask,
                        std::uint32_t flags);
    void setActorFilter(BodyId id, std::uint32_t actorGroup, std::uint32_t actorFlags);
    void setActorMetadata(BodyId id, std::int32_t objectId, std::int32_t roomId, std::int32_t soundMaterial);
    void setShapeMetadata(BodyId id, size_t shape, std::uint32_t material, float volume, bool emitter);
    void setGroupCollision(unsigned a, unsigned b, bool enabled);
    void setPairCollision(BodyId a, BodyId b, bool enabled);
    // This affects only trigger pairs with a shared, valid object ID.
    void setSelfTriggerEvents(bool enabled);

    // Events span all simulation steps performed by the last submit().
    const std::vector<CollisionEvent> &events() const;
    JointId createJoint(const JointOptions &options);
    bool hasJoint(JointId id) const;
    void removeJoint(JointId id);
    const std::vector<JointId> &brokenJoints() const;

    void configure(float step, int maxIterations, bool variable) override;
    void submit(float seconds) override;
    unsigned finish() override;

private:
    friend struct detail::QueryAccess;
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace dao::collision
