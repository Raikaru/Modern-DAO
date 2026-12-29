#include "PCH/PhysicsPCH.h"
#include "box/access.h"
#include "physics/queries.h"
#include "Physics/PhysicsScene.h"
#include "Physics/PhysicsActor.h"
#include "Physics/ISimulatable.h"
#include "GraphicsStructures/Object.h"
#include "IRoomLayout.h"
#include "Math/CollisionOutputParameter.h"
#include "Math/MathEpsilon.h"
#include "Multithreading/ScopedLock.h"
#include <algorithm>
#include <cmath>

namespace Physics {
namespace {
using namespace dao::collision;
using Lock = Multithreading::ScopedLock;

Vec3 xyz(const float *v) { return {v[0], v[1], v[2]}; }
Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 scale(Vec3 v, float s) { return {s * v.x, s * v.y, s * v.z}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(Vec3 v) { return std::sqrt(dot(v, v)); }
bool valid(Vec3 v) { return std::isfinite(dot(v, v)); }
bool positive(float x) { return x > 0 && std::isfinite(x); }

QueryFilter layers(unsigned include, bool bounds = false, unsigned exclude = 0)
{
    QueryFilter f;
    f.include = include;
    f.exclude = exclude;
    f.boundsOnly = bounds;
    return f;
}

bool linked(const ShapeInfo &info) { return info.hasUserData; }

QueryFilter volumeFilter(unsigned mask, const PhysicsScene::Excluded *ignored, bool sweeping)
{
    auto f = layers(mask);
    f.accept = [ignored, sweeping](const ShapeInfo &info) {
        if (sweeping && !linked(info)) return false;
        return !ignored || std::find(ignored->begin(), ignored->end(), unsigned(info.objectId)) == ignored->end();
    };
    return f;
}

RaycastResult record(const PhysicsScene &scene, const QueryHit &hit)
{
    RaycastResult r;
    r.point.Set(hit.point.x, hit.point.y, hit.point.z);
    r.normal.Set(hit.normal.x, hit.normal.y, hit.normal.z);
    r.collisionMask = hit.mask;
    r.objectId = hit.objectId;
    r.roomId = hit.roomId;
    r.soundMaterial = hit.soundMaterial;
    r.writtenFields = 1 | 2 | 4 | 16;
    const auto owner = scene.Owner(hit.info.body);
    if (owner.actor) {
        r.physicsActor = owner.actor;
        r.ownerSimulatable = owner.actor->GetOwnerSimulatable();
        r.writtenFields |= 8;
        // A moving model can change rooms or sound materials after creation.
        // For an owned actor the model is authoritative, including the
        // absence of a model. Only unowned area records use the baked values.
        r.roomId = -1;
        r.soundMaterial = 0;
        auto *model = r.ownerSimulatable
            ? static_cast<GraphicsStructures::Object *>(r.ownerSimulatable->GetAnimatable()) : nullptr;
        if (model) {
            if (model->room) r.roomId = model->room->roomId;
            model->GetSoundMaterial(&r.soundMaterial);
        }
    } else if (owner.controller) {
        r.roomId = -1;
        r.soundMaterial = 0;
    }
    return r;
}

bool closest(const PhysicsScene &scene, RaycastResult *out, Vec3 start, Vec3 delta, const QueryFilter &filter,
             bool openEnd = false)
{
    if (!valid(start) || !valid(delta) || length(delta) <= Math::EPSILON) return false;
    const auto h = raycastClosest(scene.simulation, start, delta, filter);
    if (!h || (openEnd && h->fraction >= 1)) return false;
    if (out) *out = record(scene, *h);
    return true;
}

// Occlusion uses an angle in degrees from the incoming ray to the silhouette
// of each primitive. Preserve the game's corner choice and 45 degree box cap.
float angle(Vec3 a, Vec3 b)
{
    const float denominator = length(a) * length(b);
    if (!(denominator > 0)) return 0;
    return std::acos(std::clamp(dot(a, b) / denominator, -1.f, 1.f)) * 57.295826f;
}

Vec3 project(Vec3 start, Vec3 delta, Vec3 point)
{
    return add(start, scale(delta, dot(sub(point, start), delta) / dot(delta, delta)));
}

float boxAngle(const Pose &pose, Vec3 half, Vec3 start, Vec3 delta, Vec3 impact)
{
    // Each bit selects a side along a local axis. This order is used to
    // break ties in the original corner scoring loop.
    constexpr int order[] = {5, 1, 3, 7, 6, 2, 0, 4};
    const auto center = project(start, delta, pose.position);
    const auto perp = sub(pose.position, center);
    Vec3 corner[8];
    float low = 0, high = 0;
    int lowIndex = order[0], highIndex = order[0];
    for (auto i : order) {
        auto p = add(pose.position, scale(pose.right, i & 1 ? half.x : -half.x));
        p = add(p, scale(pose.forward, i & 2 ? half.y : -half.y));
        corner[i] = add(p, scale(pose.up, i & 4 ? half.z : -half.z));
        const float side = dot(sub(corner[i], center), perp) < 0 ? -1.f : 1.f;
        const float score = side * dot(delta, sub(corner[i], start));
        if (score < low) {
            low = score;
            lowIndex = i;
        }
        if (score > high) {
            high = score;
            highIndex = i;
        }
    }
    const int best = -low < high ? lowIndex : highIndex;
    float result = 45;
    for (int bit : {1, 2, 4}) {
        const auto edge = sub(corner[best ^ bit], corner[best]);
        const float t = dot(sub(impact, corner[best]), edge) / dot(edge, edge);
        if (t < 0 || t > 1) continue;
        const auto edgePoint = add(corner[best], scale(edge, t));
        result = std::min(result, angle(sub(impact, start), sub(edgePoint, start)));
    }
    return result;
}

void edgeAngle(const PhysicsScene &scene, RaycastResult &out, const QueryHit &hit, Vec3 start, Vec3 delta)
{
    if (hit.kind == Kind::mesh || hit.kind == Kind::convex) return;
    const auto &actor = scene.simulation.actor(hit.info.body);
    const auto &shape = actor.shapes.at(hit.info.shape);
    const auto pose = dao::campaign::worldPose(actor.pose, shape.local);
    if (shape.kind == Kind::box) {
        out.edgeAngleDegrees = boxAngle(pose, shape.extents, start, delta, hit.point);
    } else {
        auto center = pose.position;
        if (shape.kind == Kind::capsule) {
            const auto axis = pose.forward;
            const auto closest = project(start, delta, center);
            const float numerator = dot(sub(closest, center), axis);
            const float denominator = dot(sub(add(start, delta), center), axis);
            // The original report limits this ratio to +/- cylinder height.
            const float offset = denominator ? std::clamp(numerator / denominator, -shape.height, shape.height)
                                             : (numerator < 0 ? -shape.height : shape.height);
            center = add(center, scale(axis, offset));
        }
        const auto towardRay = sub(project(start, delta, center), center);
        const auto normal = length(towardRay) > .001f ? scale(towardRay, 1.f / length(towardRay)) : Vec3{1,0,0};
        const auto edge = add(center, scale(normal, shape.radius));
        out.edgeAngleDegrees = angle(delta, sub(edge, start));
    }
    out.writtenFields |= 0x40;
}

// Equivalent to the game's yaw about Z followed by elevation about local X.
// Forward is the long axis, including for slanted segments.
Pose along(Vec3 center, Vec3 delta)
{
    Pose p;
    p.position = center;
    const float total = length(delta);
    if (total <= Math::EPSILON) return p;
    const float xy = std::hypot(delta.x, delta.y);
    if (xy > 0) p.right = {delta.y / xy, -delta.x / xy, 0};
    p.forward = scale(delta, 1.f / total);
    p.up = {p.right.y * p.forward.z, -p.right.x * p.forward.z, xy / total};
    return p;
}

bool append(const PhysicsScene &scene, PhysicsScene::Hits *out, const std::vector<QueryHit> &hits,
            std::optional<unsigned> reportedMask = {})
{
    if (out) {
        for (const auto &hit : hits) {
            auto r = record(scene, hit);
            // Sphere/box overlaps and linear sweeps return the requested
            // mask. Capsule overlaps return the actual shape's layers.
            if (reportedMask) r.collisionMask = *reportedMask;
            out->push_back(r);
        }
    }
    return !hits.empty();
}

} // namespace

bool PhysicsScene::RaycastClosestSegment(RaycastResult *out, const float *from, const float *to, unsigned mask,
                                         bool bounds)
{
    Lock lock(&mutex, true);
    const auto start = xyz(from);
    return closest(*this, out, start, sub(xyz(to), start), layers(mask, bounds));
}

bool PhysicsScene::RaycastClosestSegmentMasked(RaycastResult *out, const Math::Vector4f *from,
                                               const Math::Vector4f *to, unsigned mask, unsigned exclude, bool bounds)
{
    Lock lock(&mutex, true);
    const auto start = xyz(&from->x), delta = sub(xyz(&to->x), start);
    if (dot(delta, delta) <= Math::EPSILON) return false;
    auto filter = layers(mask, bounds, exclude);
    filter.accept = linked;
    return closest(*this, out, start, delta, filter, true);
}

bool PhysicsScene::RaycastAnySegment(const Math::Vector4f *from, const Math::Vector4f *to, unsigned mask, bool bounds)
{
    return RaycastClosestSegment(nullptr, &from->x, &to->x, mask, bounds);
}

void PhysicsScene::RaycastAllSegment(std::vector<RaycastResult> *out, const float *from, const float *to,
                                     unsigned mask, int exclude, bool computeAngle)
{
    Lock lock(&mutex, true);
    const auto start = xyz(from), delta = sub(xyz(to), start);
    if (!out || !valid(start) || !valid(delta) || dot(delta, delta) <= Math::EPSILON) return;
    auto filter = layers(mask, false, unsigned(exclude));
    filter.accept = linked;
    for (const auto &h : raycastAll(simulation, start, delta, filter)) {
        if (h.fraction >= 1) break;
        auto r = record(*this, h);
        if (computeAngle) edgeAngle(*this, r, h, start, delta);
        out->push_back(r);
    }
}

bool PhysicsScene::RaycastClosestRay(RaycastResult *out, const float *from, const float *dir, unsigned groups,
                                     unsigned mask)
{
    Lock lock(&mutex, true);
    const auto start = xyz(from), direction = xyz(dir);
    if (!valid(start) || !positive(length(direction))) return false;
    auto filter = layers(mask);
    filter.groups = groups;
    return closest(*this, out, start, rayDisplacement(simulation, start, direction), filter);
}

bool PhysicsScene::RaycastAnyRay(const float *from, const float *dir, unsigned mask, bool bounds)
{
    Lock lock(&mutex, true);
    const auto start = xyz(from), direction = xyz(dir);
    if (!valid(start) || !positive(length(direction))) return false;
    return closest(*this, nullptr, start, rayDisplacement(simulation, start, direction), layers(mask, bounds));
}

void PhysicsScene::RaycastAllRay(std::vector<RaycastResult> *out, const float *from, const float *dir, unsigned mask, int)
{
    Lock lock(&mutex, true);
    const auto start = xyz(from), direction = xyz(dir);
    if (!out || !valid(start) || !positive(length(direction))) return;
    const auto delta = rayDisplacement(simulation, start, direction);
    for (const auto &hit : raycastAll(simulation, start, delta, layers(mask)))
        out->push_back(record(*this, hit));
}

bool PhysicsScene::RaycastActor(RaycastResult *out, PhysicsActor *actor, const float *from, const float *dir,
                                unsigned mask)
{
    Lock lock(&mutex, true);
    if (!actor || actor->scene != this || !simulation.hasBody(actor->body)) return false;
    const auto direction = xyz(dir);
    const float size = length(direction);
    if (!positive(size)) return false;
    QueryFilter filter;
    // This entry skips shapes containing every bit in the supplied mask.
    filter.accept = [actor, mask](const ShapeInfo &info) {
        return info.body == actor->body && (info.mask & mask) != mask;
    };
    return closest(*this, out, xyz(from), scale(direction, 10000.f / size), filter);
}

bool PhysicsScene::OverlapSphere(Hits *out, const float *center, float radius, unsigned mask, Excluded *ignored)
{
    Lock lock(&mutex, true);
    if (!valid(xyz(center)) || !positive(radius)) return false;
    const auto query = QueryShape::sphere(xyz(center), radius);
    return append(*this, out, overlap(simulation, query, volumeFilter(mask, ignored, false)), mask);
}

bool PhysicsScene::OverlapCapsule(const Math::Vector4f *p0, const Math::Vector4f *p1, float radius,
                                  unsigned mask, Hits *out, Excluded *ignored)
{
    Lock lock(&mutex, true);
    const auto a = xyz(&p0->x), b = xyz(&p1->x);
    if (!valid(a) || !valid(b) || !positive(radius)) return false;
    const auto query = QueryShape::capsule(a, b, radius);
    // Creature placement and resize checks supply a null output list.
    return append(*this, out, overlap(simulation, query, volumeFilter(mask, ignored, false)));
}

bool PhysicsScene::OverlapBox(Hits *out, const Math::Vector4f *p0, const Math::Vector4f *p1, float height,
                              float width, unsigned mask, Excluded *ignored)
{
    Lock lock(&mutex, true);
    const auto a = xyz(&p0->x), b = xyz(&p1->x), delta = sub(b, a);
    if (!valid(a) || !valid(b) || !valid(delta) || !positive(height) || !positive(width)) return false;
    const Vec3 half{width, width + .5f * length(delta), .5f * height};
    auto center = scale(add(a, b), .5f);
    center.z += half.z;
    const auto query = QueryShape::box(along(center, delta), half);
    return append(*this, out, overlap(simulation, query, volumeFilter(mask, ignored, false)), mask);
}

bool PhysicsScene::SweepCapsule(Hits *out, const Math::Vector4f *from, const Math::Vector4f *to, float radius,
                                unsigned mask, Excluded *ignored)
{
    Lock lock(&mutex, true);
    const auto start = xyz(&from->x), delta = sub(xyz(&to->x), start);
    if (!valid(start) || !valid(delta) || !positive(radius)) return false;
    // The camera sweeps a short vertical capsule from the requested point.
    const auto query = QueryShape::capsule(start, add(start, {0,0,.1f}), radius);
    return append(*this, out, sweep(simulation, query, delta, volumeFilter(mask, ignored, true)), mask);
}

bool PhysicsScene::SweepBox(Hits *out, const Math::Vector4f *from, const Math::Vector4f *to, float height,
                            float width, unsigned mask, Excluded *ignored)
{
    Lock lock(&mutex, true);
    const auto start = xyz(&from->x), delta = sub(xyz(&to->x), start);
    if (!valid(start) || !valid(delta) || !positive(height) || !positive(width)) return false;
    const Vec3 half{width, width, .5f * height};
    const auto query = QueryShape::box(along(add(start, {0,0,half.z}), delta), half);
    return append(*this, out, sweep(simulation, query, delta, volumeFilter(mask, ignored, true)), mask);
}

} // namespace Physics
