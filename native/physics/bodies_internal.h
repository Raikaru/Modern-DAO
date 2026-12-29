#pragma once

#include "body_slots.h"
#include "world_internal.h"
#include <array>
#include <deque>
#include <map>
#include <set>
#include <tuple>

namespace dao::collision {
namespace detail {

using HullPtr = std::unique_ptr<b3HullData, decltype(&b3DestroyHull)>;
using MeshPtr = std::unique_ptr<b3MeshData, decltype(&b3DestroyMesh)>;

struct MeshRecord {
    MeshPtr geometry;
    // addMesh pins the registration. addArea releases that pin when all
    // actors have been built, leaving one reference per live mesh shape.
    size_t references = 1;
};

constexpr float bounceSpeed = 2.f;
constexpr uint32_t triggerEnter = 1, triggerLeave = 2, triggerStay = 4;
constexpr uint32_t triggerFlags = triggerEnter | triggerLeave | triggerStay;

b3Transform transform(const Pose &pose);
Pose toGame(b3Transform pose);
float mixFriction(float a, uint64_t idA, float b, uint64_t idB);
float mixRestitution(float a, uint64_t idA, float b, uint64_t idB);

// One record per game shape. All of its solver surfaces point back here.
// Moving the record would invalidate Box3D's user data.
struct ShapeRecord {
    ShapeInfo info;
    uint64_t creationOrder = 0;
    const Shape *source = nullptr;
    b3ShapeId exterior{}, inset{}, meshInset{};
    const b3MeshData *originalMesh = nullptr;
    MeshPtr localMesh{nullptr, b3DestroyMesh};
};

// Bounce correction needs to distinguish an isolated impact from a
// sequence of hits. The exact count beyond one has no effect on the solver.
enum class Impacts : uint8_t { none, isolated, multiple };

struct BodyRecord {
    Actor actor;
    BodyOptions options;
    b3BodyId body{};
    std::deque<ShapeRecord> shapes;
    size_t baseShapes = 0;
    std::optional<b3Transform> target;

    // Input to the current solver step, used for impact reporting and
    // reconciliation of isolated bounces against static scenery.
    b3Transform start{};
    b3Vec3 velocity{}, spin{}, center{}, normal{};
    Impacts impacts = Impacts::none;

    // A new or manually positioned body may never emit a movement event.
    // Publish its canonical solver pose on the next step, even if disabled.
    bool posePending = true;
};

struct JointRecord {
    JointId id;
    b3JointId joint;
    JointOptions options;
};

// Trigger direction matters. Ordinary contact pairs use body ID order.
using PairKey = std::tuple<bool, BodyId, size_t, BodyId, size_t>;
using Contacts = std::map<PairKey, CollisionEvent>;
} // namespace detail

struct World::Impl {
    b3WorldId world{};
    b3BodyId anchor{};
    detail::Slots<detail::MeshRecord> meshes;
    std::vector<detail::HullPtr> hulls;
    detail::Slots<detail::BodyRecord> bodies;
    std::vector<detail::BodyRecord *> moving;
    std::set<detail::ShapeRecord *> sensors;
    size_t shapeCount = 0;
    uint64_t nextShapeOrder = 0;
    std::array<uint32_t, 32> groups{};
    std::set<std::pair<BodyId, BodyId>> ignored;
    bool selfTriggerEvents = true;
    detail::Contacts touching;
    std::vector<CollisionEvent> events;
    // Reuse query storage across bodies and steps. Only the count returned
    // by Box3D is live. No pointers into these buffers escape collectEvents.
    std::vector<b3ContactData> contactBuffer;
    std::vector<b3ShapeId> visitorBuffer;
    // Stable user-data pointers and deterministic drive order. Removed
    // ragdoll joints relinquish their descriptors without reusing IDs.
    std::map<JointId, detail::JointRecord> joints;
    JointId nextJoint = 0;
    std::vector<JointId> broken;
    float step = port::physics::maxStep, carry = 0;
    int iterations = port::physics::maxIterations;
    bool variable = false;
    unsigned simulated = 0;

    Impl();
    ~Impl();
    detail::BodyRecord &get(BodyId id) const;
    void releaseMesh(size_t id);
    void detach(detail::ShapeRecord &record, bool bodyDestroyed = false);
    void attach(detail::BodyRecord &body, detail::ShapeRecord &record);
    void rebuild(detail::BodyRecord &body, detail::ShapeRecord &record, const Shape &shape);
    void refilter(detail::BodyRecord &body, detail::ShapeRecord &record, bool refresh = false);
    static bool filter(b3ShapeId a, b3ShapeId b, void *context);
    void stepBodies(float seconds);
    void collectEvents(bool haveDynamics);
    void driveJoints(float seconds);
    void checkJoints();
    void removeJoint(JointId id);
};

} // namespace dao::collision
