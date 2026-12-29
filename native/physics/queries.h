#pragma once

#include "world.h"
#include <functional>

namespace dao::collision {

// Group indices and DAO's per-shape layer masks are separate tests. An
// omitted include mask accepts untagged geometry too. An explicit zero
// accepts nothing. The optional predicate sees live metadata before the
// closest shape is selected. It must not modify the world.
struct QueryFilter {
    std::uint32_t groups = UINT32_MAX;
    std::optional<std::uint32_t> include;
    std::uint32_t exclude = 0;
    BodyId ignore = noBody;
    bool statics = true, dynamics = true, triggers = true;
    bool boundsOnly = false; // ray against world AABBs
    std::function<bool(const ShapeInfo &)> accept;
};

struct QueryHit : Hit {
    float fraction = 0;       // distance / displacement length
    int face = -1;            // triangle index, if applicable
    bool initialOverlap = false;
    float penetration = 0;    // separation needed along normal at the start
    Vec3 faceNormal{};        // surface slope, distinct from an edge normal
};

struct QueryShape {
    Kind kind;
    Pose pose{};              // box axes and center, or sphere center
    Vec3 extents{};
    Vec3 a{}, b{};            // capsule hemisphere centers in world coordinates
    float radius = 0;

    static QueryShape sphere(Vec3 center, float radius);
    static QueryShape capsule(Vec3 endpointA, Vec3 endpointB, float radius);
    static QueryShape box(Pose pose, Vec3 halfExtents);
};

// Convert a ray without a range limit to a finite displacement reaching
// past the bounds of every currently registered shape.
Vec3 rayDisplacement(const World &, Vec3 origin, Vec3 direction);

// Finite displacements, including the endpoint. Each shape contributes its
// first hit. Results are ordered by distance, then body and shape index.
std::vector<QueryHit> raycastAll(const World &, Vec3 origin, Vec3 displacement, const QueryFilter & = {});
std::optional<QueryHit> raycastClosest(const World &, Vec3 origin, Vec3 displacement, const QueryFilter & = {});
// Upward-facing, non-initial surface nearest the supplied world height.
// Equal height differences use the same ordering as raycastAll.
std::optional<QueryHit> raycastGround(const World &, Vec3 origin, Vec3 displacement, float referenceZ,
                                      const QueryFilter & = {});
std::vector<QueryHit> overlap(const World &, const QueryShape &, const QueryFilter & = {});
std::vector<QueryHit> sweep(const World &, const QueryShape &, Vec3 displacement, const QueryFilter & = {});

struct ControllerSettings {
    Kind kind = Kind::capsule;
    float radius = 0, height = 0; // cylinder height between hemisphere centers
    Vec3 extents{};               // axis-aligned box half dimensions
    float skin = port::physics::controllerSkin;
    float step = port::physics::stepOffset;
    float minDistance = port::physics::minMove;
    float slopeLimit = .5f;       // cosine of the steepest walkable slope
    int upAxis = 2;
    float capsuleSlideOffset = 0; // directional offset for capsule wall slides
    // The original creature code tests placement and grows its own capsule.
    // Such callers can leave an existing overlap without an automatic push.
    bool recoverOverlaps = true;

    // Game descriptors replace dimensions, slope, step, skin and up axis.
    // This also supplies the creature defaults for stand-alone movement.
    static ControllerSettings campaign();
};

struct ControllerHit : QueryHit {
    Vec3 direction{};
    float length = 0;
};

struct ControllerMotion : Motion {
    std::vector<ControllerHit> hits;
};

// One call moves by the supplied displacement, including any requested
// gravity. The caller owns the actor pose and can retry with step = 0 on a
// ceiling hit. Set ignore to the controller's own body. Use accept to handle
// controller interactions when the game also marks those bodies as triggers.
ControllerMotion moveController(const World &, const ControllerSettings &, Vec3 center, Vec3 displacement,
                                const QueryFilter & = {});
// Identical movement and flags without building a per-contact report.
Motion moveControllerSummary(const World &, const ControllerSettings &, Vec3 center, Vec3 displacement,
                             const QueryFilter & = {});

namespace detail {
// Movement must ignore a separating contact on one triangle while still
// considering other triangles of the same mesh.
std::optional<QueryHit> blockingSweep(const World &, const QueryShape &, Vec3 displacement, const QueryFilter &,
                                     bool ignorePenetration);
}

} // namespace dao::collision
