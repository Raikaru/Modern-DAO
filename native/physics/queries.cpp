#include "queries.h"
#include "world_internal.h"
#include <box3d/constants.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace dao::collision {
using namespace detail;

QueryShape QueryShape::sphere(Vec3 center, float radius)
{
    QueryShape q{Kind::sphere};
    q.pose.position = center;
    q.radius = radius;
    return q;
}

QueryShape QueryShape::capsule(Vec3 endpointA, Vec3 endpointB, float radius)
{
    QueryShape q{Kind::capsule};
    q.a = endpointA;
    q.b = endpointB;
    q.radius = radius;
    return q;
}

QueryShape QueryShape::box(Pose pose, Vec3 halfExtents)
{
    QueryShape q{Kind::box};
    q.pose = pose;
    q.extents = halfExtents;
    return q;
}

namespace {

bool valid(b3Vec3 v)
{
    return b3IsValidVec3(v) && std::isfinite(b3LengthSquared(v));
}

b3QueryFilter broadPhase(const QueryFilter &filter, uint64_t bit)
{
    auto result = b3DefaultQueryFilter();
    result.maskBits = filter.groups;
    result.categoryBits = bit;
    return result;
}

bool accepts(const QueryFilter &filter, const ShapeInfo &info)
{
    return info.body != filter.ignore &&
           (info.type == BodyType::fixed ? filter.statics : filter.dynamics) &&
           (filter.triggers || !(info.flags & 7u)) &&
           (!filter.include || (*filter.include & info.mask)) && !(filter.exclude & info.mask) &&
           (!filter.accept || filter.accept(info));
}

QueryHit hit(const ShapeInfo &info, b3Vec3 point, b3Vec3 normal, float fraction, float length, int face)
{
    QueryHit h{};
    static_cast<Hit &>(h) = {info.kind, toGame(point), toGame(normal), fraction * length,
                             info.objectId, info.roomId, info.soundMaterial, info.mask, info};
    h.fraction = fraction;
    h.face = info.kind == Kind::mesh ? face : -1;
    h.initialOverlap = fraction == 0;
    h.faceNormal = h.normal;
    return h;
}

bool nearer(const QueryHit &a, const QueryHit &b)
{
    return std::tie(a.fraction, a.info.body, a.info.shape, a.face) <
           std::tie(b.fraction, b.info.body, b.info.shape, b.face);
}

// Shape_GetAABB includes the solver's speculative margin. Bounds-only
// gameplay rays require the bounds of the actual geometry.
b3AABB bounds(b3ShapeId id, b3Transform pose)
{
    switch (b3Shape_GetType(id)) {
    case b3_hullShape: {
        const auto *hull = b3Shape_GetHull(id);
        const auto *p = b3GetHullPoints(hull);
        const auto first = b3TransformPoint(pose, p[0]);
        b3AABB a{first, first};
        for (int i = 1; i < hull->vertexCount; ++i) {
            const auto v = b3TransformPoint(pose, p[i]);
            a = {b3Min(a.lowerBound, v), b3Max(a.upperBound, v)};
        }
        return a;
    }
    case b3_capsuleShape: {
        const auto c = b3Shape_GetCapsule(id);
        return b3ComputeCapsuleAABB(&c, pose);
    }
    case b3_sphereShape: {
        const auto s = b3Shape_GetSphere(id);
        return b3ComputeSphereAABB(&s, pose);
    }
    case b3_meshShape: {
        const auto m = b3Shape_GetMesh(id);
        return b3ComputeMeshAABB(m.data, pose, m.scale);
    }
    default:
        throw std::runtime_error("unknown scene geometry");
    }
}

struct RayQuery {
    const QueryFilter &filter;
    b3Vec3 origin, delta;
    float length;
    // A single terrain intersection is common. Selection queries keep it
    // in the caller's result, with the vector for any additional surfaces.
    std::optional<QueryHit> *first;
    std::vector<QueryHit> hits;

    void add(const ShapeInfo &info, float fraction, b3Vec3 normal, int face)
    {
        if (!(fraction >= 0 && fraction <= 1)) return;
        // The campaign skips rays starting inside boxes. Initial sphere
        // and capsule overlaps are reported at the ray origin.
        if (fraction == 0 && info.kind == Kind::box && !filter.boundsOnly) return;
        if (fraction == 0 && b3LengthSquared(normal) == 0)
            normal = b3MulSV(-1.f / length, delta);
        const auto h = hit(info, b3MulAdd(origin, fraction, delta), normal, fraction, length, face);
        if (first && !*first) *first = h;
        else hits.push_back(h);
    }

    static float collect(b3ShapeId id, b3Pos, b3Vec3 normal, float fraction, uint64_t, int face, int, void *data)
    {
        auto &ray = *static_cast<RayQuery *>(data);
        const auto &info = QueryAccess::metadata(id);
        if (accepts(ray.filter, info)) ray.add(info, fraction, normal, face);
        return 1;
    }

    void boxBounds(const ShapeInfo &info, const b3AABB &box)
    {
        float enter = 0, leave = 1;
        b3Vec3 normal{};
        for (const auto axis : {b3Vec3_axisX, b3Vec3_axisY, b3Vec3_axisZ}) {
            const float v = b3Dot(delta, axis), start = b3Dot(origin, axis);
            const float lo = b3Dot(box.lowerBound, axis), hi = b3Dot(box.upperBound, axis);
            if (v == 0) {
                if (start < lo || start > hi) return;
                continue;
            }
            const float first = ((v > 0 ? lo : hi) - start) / v;
            const float last = ((v > 0 ? hi : lo) - start) / v;
            if (first > enter) {
                enter = first;
                normal = v > 0 ? b3Neg(axis) : axis;
            }
            leave = std::min(leave, last);
            if (leave < enter) return;
        }
        add(info, enter, normal, -1);
    }

    // DAO allows a 10 micrometre gap on a parallel face of a placed box
    // after testing exact world bounds. Test its actual hull planes because
    // a compound actor may also rotate the box in body space.
    void parallelFace(b3ShapeId id, const ShapeInfo &info, b3Transform pose)
    {
        const auto box = bounds(id, pose);
        if (origin.x < box.lowerBound.x || origin.x > box.upperBound.x ||
            origin.y < box.lowerBound.y || origin.y > box.upperBound.y) return;
        const auto *hull = b3Shape_GetHull(id);
        const auto *planes = b3GetHullPlanes(hull);
        const auto start = b3InvTransformPoint(pose, origin);
        const auto path = b3InvRotateVector(pose.q, delta);
        float enter = 0, leave = 1;
        b3Vec3 normal{};
        for (int i = 0; i < hull->faceCount; ++i) {
            const auto &p = planes[i];
            const float distance = p.offset - b3Dot(p.normal, start);
            const float speed = b3Dot(p.normal, path);
            if (std::abs(speed) <= 1.e-6f * length) {
                if (distance < -1.e-5f) return;
                continue;
            }
            const float t = distance / speed;
            if (speed > 0) leave = std::min(leave, t);
            else if (t > enter) {
                enter = t;
                normal = p.normal;
            }
            if (leave < enter) return;
        }
        if (enter > 0) add(info, enter, b3RotateVector(pose.q, normal), -1);
    }

    static bool candidate(b3ShapeId id, void *data)
    {
        auto &ray = *static_cast<RayQuery *>(data);
        const auto &info = QueryAccess::metadata(id);
        if (!accepts(ray.filter, info)) return true;
        if (ray.filter.boundsOnly) {
            ray.boxBounds(info, bounds(id, b3Body_GetTransform(b3Shape_GetBody(id))));
            return true;
        }
        const auto result = QueryAccess::raycast(id, ray.origin, ray.delta);
        if (result.hit) ray.add(info, result.fraction, result.normal, result.triangleIndex);
        else if (info.kind == Kind::box && info.type == BodyType::fixed)
            ray.parallelFace(id, info, b3Body_GetTransform(b3Shape_GetBody(id)));
        return true;
    }

    // Box3D mesh casting uses a half-open interval. Check the endpoint
    // separately without extending the permitted distance or rounding off
    // the beginning of a long ray.
    static bool endpoint(b3ShapeId id, void *data)
    {
        auto &ray = *static_cast<RayQuery *>(data);
        const auto &info = QueryAccess::metadata(id);
        if (info.kind != Kind::mesh || !accepts(ray.filter, info)) return true;
        const auto seen = [&](const QueryHit &h) {
            return h.info.body == info.body && h.info.shape == info.shape;
        };
        if (ray.first && *ray.first && seen(**ray.first)) return true;
        if (std::any_of(ray.hits.begin(), ray.hits.end(), seen)) return true;
        const auto result = QueryAccess::raycast(id, ray.origin, b3MulSV(2, ray.delta));
        if (result.hit) ray.add(info, 2 * result.fraction, result.normal, result.triangleIndex);
        return true;
    }
};

} // namespace

Vec3 rayDisplacement(const World &world, Vec3 origin, Vec3 direction)
{
    const auto start = toBox(origin), d = toBox(direction);
    if (!valid(start) || !valid(d) || !(b3Length(d) > 0)) throw std::invalid_argument("invalid ray");
    const auto box = QueryAccess::world(world);
    const auto a = b3World_GetBounds(box);
    const auto far = b3Max(b3Abs(b3Sub(a.lowerBound, start)), b3Abs(b3Sub(a.upperBound, start)));
    return toGame(b3MulSV((1.f + b3Length(far)) / b3Length(d), d));
}

namespace {
std::vector<QueryHit> collectRay(const World &world, Vec3 origin, Vec3 displacement, const QueryFilter &filter,
                                 std::optional<QueryHit> *first)
{
    const auto start = toBox(origin), path = toBox(displacement), end = b3Add(start, path);
    if (!valid(start) || !valid(path) || !valid(end)) throw std::invalid_argument("invalid ray");
    if (!filter.groups || !(b3LengthSquared(path) > 0)) return {};
    const auto scene = QueryAccess::world(world);
    const auto query = broadPhase(filter, rayBit);
    RayQuery ray{filter, start, path, b3Length(path), first, {}};
    if (filter.boundsOnly || (path.x == 0 && path.y == 0)) {
        const b3AABB line{b3Min(start, end), b3Max(start, end)};
        b3World_OverlapAABB(scene, line, query, RayQuery::candidate, &ray);
    } else {
        b3World_CastRay(scene, start, path, query, RayQuery::collect, &ray);
    }
    if (!filter.boundsOnly) b3World_OverlapAABB(scene, {end, end}, query, RayQuery::endpoint, &ray);
    return std::move(ray.hits);
}

std::optional<QueryHit> selectRay(const World &world, Vec3 origin, Vec3 displacement, const QueryFilter &filter,
                                  std::optional<float> ground)
{
    std::optional<QueryHit> best;
    const auto extra = collectRay(world, origin, displacement, filter, &best);
    const auto eligible = [&](const QueryHit &h) { return !ground || (h.normal.z > 0 && !h.initialOverlap); };
    if (best && !eligible(*best)) best.reset();
    for (const auto &h : extra) {
        if (!eligible(h)) continue;
        if (best && ground) {
            const float d = std::abs(h.point.z - *ground);
            const float previous = std::abs(best->point.z - *ground);
            if (d > previous) continue;
            if (d < previous) {
                best = h;
                continue;
            }
        }
        if (!best || nearer(h, *best)) best = h;
    }
    return best;
}
} // namespace

std::vector<QueryHit> raycastAll(const World &world, Vec3 origin, Vec3 displacement, const QueryFilter &filter)
{
    auto hits = collectRay(world, origin, displacement, filter, nullptr);
    std::sort(hits.begin(), hits.end(), nearer);
    return hits;
}

std::optional<QueryHit> raycastClosest(const World &world, Vec3 origin, Vec3 displacement, const QueryFilter &filter)
{
    return selectRay(world, origin, displacement, filter, {});
}

std::optional<QueryHit> raycastGround(const World &world, Vec3 origin, Vec3 displacement, float referenceZ,
                                      const QueryFilter &filter)
{
    if (!std::isfinite(referenceZ)) throw std::invalid_argument("invalid ground height");
    return selectRay(world, origin, displacement, filter, referenceZ);
}

namespace {

// Work in a frame centered on the query. Both distance and penetration
// calculations can then resolve small clearances in large outdoor areas.
constexpr float tolerance = 1.e-5f;

struct Convex {
    b3Vec3 points[B3_MAX_HULL_VERTICES];
    int count = 0;
    float radius = 0;
    b3Vec3 edges[3]{}; // independent axes for boxes, edge directions otherwise
    int edgeCount = 0;
    b3Vec3 face{};     // triangle winding normal
    const b3HullData *polytope = nullptr;
    b3Quat orientation{};

    b3ShapeProxy proxy() const { return {points, count, radius}; }

    void rounded(b3Vec3 a, b3Vec3 b, float r)
    {
        radius = r;
        points[count++] = a;
        if (b3DistanceSquared(a, b) > 0) {
            points[count++] = b;
            edges[edgeCount++] = b3Normalize(b3Sub(b, a));
        }
    }

    void triangle(b3Vec3 a, b3Vec3 b, b3Vec3 c)
    {
        points[count++] = a;
        points[count++] = b;
        points[count++] = c;
        edgeCount = 3;
        face = b3Normalize(b3Cross(b3Sub(b, a), b3Sub(c, a)));
    }

    // GJK and back-face rejection need no triangle edge directions. Only
    // normalize them when the separating-axis fallback actually runs.
    b3Vec3 edge(int i) const
    {
        if (count == 3 && !polytope) return b3Normalize(b3Sub(points[(i+1)%3], points[i]));
        return edges[i];
    }

    void hull(const b3HullData *hull, b3Transform pose)
    {
        polytope = hull;
        orientation = pose.q;
        const auto *p = b3GetHullPoints(hull);
        if (hull->vertexCount > B3_MAX_HULL_VERTICES)
            throw std::invalid_argument("hull exceeds Box3D vertex limit");
        for (int i = 0; i < hull->vertexCount; ++i) points[count++] = b3TransformPoint(pose, p[i]);
    }
};

b3Vec3 makeQuery(const QueryShape &q, Convex &shape)
{
    if (q.kind == Kind::box) {
        const auto h = toBox(q.extents);
        auto x = toBox(q.pose.right), y = toBox(q.pose.forward), z = toBox(q.pose.up);
        if (!valid(h) || !(h.x > 0 && h.y > 0 && h.z > 0) ||
            !valid(x) || !valid(y) || !valid(z) ||
            std::abs(b3Dot(x, b3Cross(y, z))) < 1.e-6f)
            throw std::invalid_argument("invalid query box");
        // Game matrices are subject to small roundoff. Restore orthogonality.
        x = b3Normalize(x);
        z = b3Normalize(b3Cross(x, y));
        y = b3Cross(z, x);
        shape.edges[shape.edgeCount++] = x;
        shape.edges[shape.edgeCount++] = y;
        shape.edges[shape.edgeCount++] = z;
        for (int i = 0; i < 8; ++i) {
            auto v = b3MulSV(i & 1 ? h.x : -h.x, x);
            v = b3MulAdd(v, i & 2 ? h.y : -h.y, y);
            shape.points[shape.count++] = b3MulAdd(v, i & 4 ? h.z : -h.z, z);
        }
        return toBox(q.pose.position);
    }
    if ((q.kind != Kind::sphere && q.kind != Kind::capsule) ||
        !(q.radius > 0) || !std::isfinite(q.radius))
        throw std::invalid_argument("invalid rounded query");
    const auto a = toBox(q.kind == Kind::sphere ? q.pose.position : q.a);
    const auto b = q.kind == Kind::sphere ? a : toBox(q.b);
    if (!valid(a) || !valid(b)) throw std::invalid_argument("invalid endpoints");
    const auto center = b3Lerp(a, b, .5f);
    shape.rounded(b3Sub(a, center), b3Sub(b, center), q.radius);
    return center;
}

struct Contact {
    float fraction = 0, depth = 0;
    b3Vec3 normal{}, point{};
};

// For two polyhedra, intersect their intervals of overlap on the face
// normals and edge cross products. This works at zero clearance, where a
// distance query alone cannot distinguish a flat floor from a side wall.
// The same axes give an escape direction when rounded cores intersect.
struct AxisTest {
    const Convex &a, &b;
    b3Vec3 path;
    float enter = 0, leave = 1, depth = std::numeric_limits<float>::max();
    b3Vec3 entryNormal{}, escapeNormal{};

    static std::pair<float, float> project(const Convex &s, b3Vec3 axis)
    {
        float lo = b3Dot(s.points[0], axis), hi = lo;
        for (int i = 1; i < s.count; ++i) {
            const auto dot = b3Dot(s.points[i], axis);
            lo = std::min(lo, dot);
            hi = std::max(hi, dot);
        }
        return {lo - s.radius, hi + s.radius};
    }

    bool test(b3Vec3 axis)
    {
        if (b3LengthSquared(axis) < 1.e-12f) return true;
        axis = b3Normalize(axis);
        const auto [alo, ahi] = project(a, axis);
        const auto [blo, bhi] = project(b, axis);
        const float left = bhi - alo, right = ahi - blo;
        const float v = b3Dot(path, axis);
        if (std::min(left, right) < depth) {
            depth = std::min(left, right);
            escapeNormal = left < right || (left == right && v > 0) ? b3Neg(axis) : axis;
        }
        if (v == 0) return left >= -tolerance && right >= -tolerance;
        const float first = (v > 0 ? -left : right) / v;
        const float last = (v > 0 ? right : -left) / v;
        if (first > enter) {
            enter = first;
            entryNormal = v > 0 ? b3Neg(axis) : axis;
        }
        leave = std::min(leave, last);
        return enter <= leave;
    }

    bool run(Contact &contact)
    {
        if (a.count == 3 && !test(a.face)) return false;
        if (b.count == 8)
            for (auto n : b.edges)
                if (!test(n)) return false;
        if (a.polytope) {
            const auto *planes = b3GetHullPlanes(a.polytope);
            for (int i = 0; i < a.polytope->faceCount; ++i)
                if (!test(b3RotateVector(a.orientation, planes[i].normal))) return false;
            const auto *edges = b3GetHullEdges(a.polytope);
            for (int i = 0; i < a.polytope->edgeCount; ++i) {
                const int twin = edges[i].twin;
                if (twin < i) continue;
                const auto edge = b3Sub(a.points[edges[twin].origin], a.points[edges[i].origin]);
                for (int j = 0; j < b.edgeCount; ++j)
                    if (!test(b3Cross(edge, b.edges[j]))) return false;
            }
        }
        for (int i = 0; i < a.edgeCount; ++i) {
            const auto edge = a.edge(i);
            for (int j = 0; j < b.edgeCount; ++j)
                if (!test(b3Cross(edge, b.edges[j]))) return false;
        }
        if (depth == std::numeric_limits<float>::max()) {
            // Coincident sphere centers or collinear capsule segments.
            const auto axis = a.edgeCount ? b3Perp(a.edge(0)) :
                              b.edgeCount ? b3Perp(b.edges[0]) : b3Vec3_axisZ;
            if (!test(axis)) return false;
        }
        contact.fraction = enter;
        contact.depth = std::max(depth, 0.f);
        contact.normal = enter > 0 ? entryNormal : escapeNormal;
        // Obtain a point on the target feature, including edge contacts.
        b3DistanceInput input{a.proxy(), b.proxy(), b3Transform_identity, false};
        input.transform.p = b3MulAdd(b3MulSV(enter, path), contact.depth + .001f, contact.normal);
        b3SimplexCache cache{};
        const auto distance = b3ShapeDistance(&input, &cache, nullptr, 0);
        contact.point = b3MulAdd(distance.pointA, a.radius, contact.normal);
        return true;
    }
};

bool cast(const Convex &a, const Convex &b, b3Vec3 path, Contact &contact)
{
    const float radius = a.radius + b.radius;
    if (radius == 0) return AxisTest{a, b, path}.run(contact);

    // Conservative advancement using Box3D's GJK distance. The solver's
    // shape cast subtracts a contact slop and returns a zero normal on an
    // initial overlap. Gameplay needs the actual skins and an escape normal.
    b3DistanceInput input{a.proxy(), b.proxy(), b3Transform_identity, false};
    b3SimplexCache cache{};
    float t = 0;
    for (int i = 0; i < 24; ++i) {
        input.transform.p = b3MulSV(t, path);
        const auto d = b3ShapeDistance(&input, &cache, nullptr, 0);
        if (d.distance <= tolerance) return AxisTest{a, b, path}.run(contact);
        const auto n = b3Normalize(b3Sub(d.pointB, d.pointA));
        const float gap = d.distance - radius;
        if (gap <= tolerance) {
            contact = {t, std::max(0.f, -gap), n, b3MulAdd(d.pointA, a.radius, n)};
            return true;
        }
        const float approach = -b3Dot(n, path);
        if (approach <= 0 || gap > (1 - t) * approach + tolerance) return false;
        const float next = std::min(1.f, t + gap / approach);
        if (next <= t) return false;
        t = next;
    }
    return false;
}

struct ShapeQuery {
    const QueryFilter &filter;
    const Convex &moving;
    b3Vec3 origin, delta;
    float length;
    b3AABB swept;
    bool blocking, ignorePenetration;
    std::vector<QueryHit> hits;
    std::optional<QueryHit> closest;

    struct Target {
        ShapeQuery &q;
        const ShapeInfo &info;
        b3Transform pose;
        b3ShapeId id;
        std::optional<QueryHit> first;

        // A pre-existing overlap at one end of the controller does not
        // disqualify a later collision at the other hemisphere. This occurs
        // on slanted logs and branches made of long capsules.
        bool otherEnd(const Convex &fixed, Contact &contact) const
        {
            if (fixed.count != 2 || q.moving.count != 2) return false;
            const b3Capsule target{fixed.points[0], fixed.points[1], fixed.radius + q.moving.radius};
            bool found = false;
            for (int i = 0; i < 2; ++i) {
                const b3RayCastInput ray{q.moving.points[i], q.delta, 1.f};
                const auto cast = b3RayCastCapsule(&target, &ray);
                if (!cast.hit || cast.fraction <= 0 || (found && cast.fraction >= contact.fraction)) continue;
                contact = {cast.fraction, 0, cast.normal, b3MulSub(cast.point, q.moving.radius, cast.normal)};
                found = true;
            }
            return found;
        }

        // Campaign box faces consist of two triangles. A capsule starting
        // inside one can still move into the other at their shared edge.
        // This matters when a step retries at ground level on a steep box.
        bool otherTriangle(Contact &contact) const
        {
            // Only a shell overlap can have a second, front-facing contact.
            // Keep the upward clearance pass on the exterior of the box.
            if (q.moving.count != 2 || contact.depth >= q.moving.radius ||
                b3Dot(q.moving.edges[0], q.delta) > 0) return false;
            const auto &box = QueryAccess::shape(id);
            const auto center = b3TransformPoint(pose, toBox(box.local.position));
            const b3Vec3 axes[] = {
                b3RotateVector(pose.q, toBox(box.local.right)),
                b3RotateVector(pose.q, toBox(box.local.forward)),
                b3RotateVector(pose.q, toBox(box.local.up))
            };
            const float half[] = {box.extents.x, box.extents.y, box.extents.z};
            const auto normal = contact.normal;
            for (int i = 0; i < 3; ++i) {
                const float side = b3Dot(axes[i], normal);
                if (std::abs(side) < .9999f || side * b3Dot(axes[i], q.delta) >= -tolerance * q.length) continue;
                const auto mid = b3MulAdd(center, std::copysign(half[i], side), axes[i]);
                const int u = (i + 1) % 3, v = (i + 2) % 3;
                // In box coordinates the -X and +Z faces have the
                // opposite diagonal to the other four faces.
                const bool flip = (i == 0 && side < 0) || (i == 2 && side > 0);
                const auto d = b3MulAdd(b3MulSV(half[u], axes[u]), flip ? -half[v] : half[v], axes[v]);
                Convex diagonal;
                diagonal.rounded(b3Sub(mid, d), b3Add(mid, d), 0);
                return cast(diagonal, q.moving, q.delta, contact) && contact.fraction > 0 &&
                       b3Dot(contact.normal, normal) > 0;
            }
            return false;
        }

        void consider(const Convex &fixed, int face = -1)
        {
            // Mesh casting is one-sided. An overlap query still sees
            // penetrating geometry from either side of the triangle.
            const bool back = face >= 0 && b3Dot(fixed.face, q.delta) >= 0;
            if (q.blocking && back) return;
            Contact contact{};
            if (!cast(fixed, q.moving, back ? b3Vec3_zero : q.delta, contact)) return;
            if (q.ignorePenetration && contact.fraction == 0 && contact.depth > tolerance) {
                if (info.kind == Kind::box ? !otherTriangle(contact) : !otherEnd(fixed, contact)) return;
            }
            if (q.blocking && b3Dot(contact.normal, q.delta) >= -tolerance * q.length) return;
            auto h = hit(info, b3Add(q.origin, contact.point), contact.normal, contact.fraction, q.length, face);
            h.penetration = contact.depth;
            if (face >= 0) h.faceNormal = toGame(fixed.face);
            // Two triangles sharing an edge can give the same contact
            // within solver precision. Preserve the earliest contact and
            // use the more opposing face to decide if the slope is walkable.
            constexpr float seam = 5 * tolerance;
            if (first && q.blocking && face >= 0 && h.fraction > 0 &&
                std::abs(h.distance - first->distance) < seam &&
                b3DistanceSquared(toBox(h.point), toBox(first->point)) < seam * seam &&
                b3Dot(toBox(h.normal), toBox(first->normal)) > .9999f) {
                if (b3Dot(fixed.face, q.delta) < b3Dot(toBox(first->faceNormal), q.delta)) {
                    first->face = h.face;
                    first->faceNormal = h.faceNormal;
                } else {
                    h.face = first->face;
                    h.faceNormal = first->faceNormal;
                }
            }
            if (!first || h.fraction < first->fraction ||
                (h.fraction == first->fraction && (h.penetration > first->penetration ||
                 (h.penetration == first->penetration && h.face < first->face))))
                first = h;
        }

        static bool triangle(b3Vec3 a, b3Vec3 b, b3Vec3 c, int face, void *data)
        {
            auto &t = *static_cast<Target *>(data);
            Convex fixed;
            fixed.triangle(b3TransformPoint(t.pose, a), b3TransformPoint(t.pose, b), b3TransformPoint(t.pose, c));
            t.consider(fixed, face);
            return true;
        }

        void test()
        {
            Convex fixed;
            switch (b3Shape_GetType(id)) {
            case b3_meshShape: {
                const auto mesh = b3Shape_GetMesh(id);
                const auto box = b3AABB_Transform(b3InvertTransform(pose), q.swept);
                b3QueryMesh(&mesh, box, triangle, this);
                return;
            }
            case b3_hullShape:
                fixed.hull(b3Shape_GetHull(id), pose);
                break;
            case b3_sphereShape: {
                const auto s = b3Shape_GetSphere(id);
                const auto center = b3TransformPoint(pose, s.center);
                fixed.rounded(center, center, s.radius);
                break;
            }
            case b3_capsuleShape: {
                const auto c = b3Shape_GetCapsule(id);
                fixed.rounded(b3TransformPoint(pose, c.center1), b3TransformPoint(pose, c.center2), c.radius);
                break;
            }
            default:
                throw std::runtime_error("unknown scene geometry");
            }
            consider(fixed);
        }
    };

    static bool candidate(b3ShapeId id, void *data)
    {
        auto &q = *static_cast<ShapeQuery *>(data);
        const auto &info = QueryAccess::metadata(id);
        if (!accepts(q.filter, info)) return true;
        const auto pose = b3ToRelativeTransform(b3Body_GetTransform(b3Shape_GetBody(id)), q.origin);
        Target target{q, info, pose, id, {}};
        target.test();
        if (target.first) {
            if (!q.blocking) q.hits.push_back(*target.first);
            else if (!q.closest || nearer(*target.first, *q.closest)) q.closest = target.first;
        }
        return true;
    }
};

ShapeQuery runSweep(const World &world, const QueryFilter &filter, const Convex &shape, b3Vec3 center,
                    b3Vec3 path, bool blocking, bool ignorePenetration = false)
{
    if (!valid(path) || !valid(center) || !valid(b3Add(center, path)))
        throw std::invalid_argument("invalid sweep");
    const auto start = b3MakeAABB(shape.points, shape.count, shape.radius + tolerance);
    const auto box = b3AABB_Union(start, b3OffsetAABB(start, path));
    ShapeQuery q{filter, shape, center, path, b3Length(path), box, blocking, ignorePenetration, {}, {}};
    if (filter.groups)
        b3World_OverlapAABB(QueryAccess::world(world), b3OffsetAABB(box, center),
                            broadPhase(filter, sceneBit), ShapeQuery::candidate, &q);
    return q;
}

} // namespace

std::vector<QueryHit> sweep(const World &world, const QueryShape &query, Vec3 displacement, const QueryFilter &filter)
{
    Convex shape;
    const auto center = makeQuery(query, shape);
    auto result = runSweep(world, filter, shape, center, toBox(displacement), false);
    std::sort(result.hits.begin(), result.hits.end(), nearer);
    return std::move(result.hits);
}

std::vector<QueryHit> overlap(const World &world, const QueryShape &query, const QueryFilter &filter)
{
    return sweep(world, query, {}, filter);
}

std::optional<QueryHit> detail::blockingSweep(const World &world, const QueryShape &query, Vec3 displacement,
                                             const QueryFilter &filter, bool ignorePenetration)
{
    Convex shape;
    const auto center = makeQuery(query, shape);
    return runSweep(world, filter, shape, center, toBox(displacement), true, ignorePenetration).closest;
}

} // namespace dao::collision
