#include "world_internal.h"
#include <Math/MathEpsilon.h>
#include <box3d/constants.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::collision::detail {
namespace settings = dao::port::physics;
namespace {
struct Sweep {
    float fraction = 1;
    b3Vec3 normal{};
    bool hit = false;
    float slope = 1;
};

struct Cast {
    const b3ShapeProxy &shape;
    b3Vec3 center, path;
    Sweep best{};

    struct Triangles {
        Cast &cast;
        b3Transform relative;

        // On a vertical sweep, contact with the face interior has a
        // closed form. Only the leading hemisphere can reach the plane
        // first. Edges and ambiguous starts still go through Box3D.
        static bool faceContact(Cast &s, const b3Vec3 *p, b3Vec3 face)
        {
            const auto n = b3Normalize(face);
            if (std::abs(n.z) < .001f) return false;
            const auto tip = s.shape.points[n.z > 0 ? 0 : 1];
            const float radius = s.shape.radius - B3_LINEAR_SLOP;
            const float gap = b3Dot(n, b3Sub(tip, p[0])) - radius;
            if (gap < B3_LINEAR_SLOP) return false;
            const float fraction = gap / (-s.path.z * n.z);
            if (fraction >= s.best.fraction) return true;
            const auto point = b3MulSub(b3MulAdd(tip, fraction, s.path), radius, n);
            for (int i = 0; i < 3; ++i) {
                const auto edge = b3Sub(p[(i+1) % 3], p[i]);
                if (b3Dot(b3Cross(edge, b3Sub(point, p[i])), n) <= 0) return false;
            }
            s.best = {fraction, n, true, n.z};
            return true;
        }

        static bool triangle(b3Vec3 a, b3Vec3 b, b3Vec3 c, int, void *data)
        {
            auto &t = *static_cast<Triangles *>(data);
            auto &s = t.cast;
            const b3Vec3 points[] = {b3TransformPoint(t.relative, a), b3TransformPoint(t.relative, b),
                                     b3TransformPoint(t.relative, c)};
            const auto face = b3Cross(b3Sub(points[1], points[0]), b3Sub(points[2], points[0]));
            if (b3Dot(face, s.path) >= 0) return true;
            if (s.path.x == 0 && s.path.y == 0 && faceContact(s, points, face)) return true;
            b3ShapeCastPairInput input{};
            input.proxyA = {points, 3, 0};
            input.proxyB = s.shape;
            input.transform = b3Transform_identity;
            input.translationB = s.path;
            input.maxFraction = s.best.fraction;
            const auto out = b3ShapeCast(&input);
            if (out.hit && out.fraction > 0 && out.fraction < s.best.fraction)
                s.best = {out.fraction, out.normal, true, b3Normalize(face).z};
            return true;
        }
    };

    b3AABB bounds() const
    {
        const auto lo = b3Add(b3Min(b3Vec3_zero, path), shape.points[0]);
        const auto hi = b3Add(b3Max(b3Vec3_zero, path), shape.points[1]);
        return b3AABB_Inflate({lo, hi}, shape.radius);
    }

    static bool testShape(b3ShapeId id, void *data)
    {
        auto &s = *static_cast<Cast *>(data);
        const auto kind = b3Shape_GetType(id);
        const auto body = b3Body_GetTransform(b3Shape_GetBody(id));
        const auto relative = b3ToRelativeTransform(body, s.center);
        if (kind == b3_meshShape) {
            // Test each face once. An initial overlap can clip a whole-mesh
            // cast to zero and hide other faces that support the character.
            Triangles test{s, relative};
            const auto bounds = b3AABB_Transform(b3InvertTransform(relative), s.bounds());
            const auto mesh = b3Shape_GetMesh(id);
            b3QueryMesh(&mesh, bounds, Triangles::triangle, &test);
            return true;
        }
        const b3Vec3 points[] = {b3InvTransformPoint(relative, s.shape.points[0]),
                                 b3InvTransformPoint(relative, s.shape.points[1])};
        const auto delta = b3InvRotateVector(body.q, s.path);
        const b3ShapeCastInput input{{points, 2, s.shape.radius}, delta, s.best.fraction, false};
        b3CastOutput out{};
        if (kind == b3_hullShape) {
            out = b3ShapeCastHull(b3Shape_GetHull(id), &input);
        } else if (kind == b3_sphereShape) {
            const auto sphere = b3Shape_GetSphere(id);
            out = b3ShapeCastSphere(&sphere, &input);
        } else if (kind == b3_capsuleShape) {
            auto capsule = b3Shape_GetCapsule(id);
            out = b3ShapeCastCapsule(&capsule, &input);
            if (out.hit && out.fraction == 0) {
                // An overlapping end does not rule out a later contact at
                // the opposite end of the capsule.
                capsule.radius += s.shape.radius - B3_LINEAR_SLOP;
                for (auto start : points) {
                    const b3RayCastInput ray{start, delta, s.best.fraction};
                    const auto hit = b3RayCastCapsule(&capsule, &ray);
                    if (hit.hit && hit.fraction > 0 && hit.fraction < s.best.fraction)
                        s.best = {hit.fraction, b3RotateVector(body.q, hit.normal), true, 1};
                }
            }
        }
        if (out.hit && out.fraction > 0 && out.fraction <= s.best.fraction)
            s.best = {out.fraction, b3RotateVector(body.q, out.normal), true, 1};
        return true;
    }
};

struct Controller {
    b3WorldId world;
    b3Vec3 endpoints[2];
    float radius;

    Controller(b3WorldId w, settings::Capsule cap) : world(w),
        endpoints{{0, 0, -.5f * cap.height}, {0, 0, .5f * cap.height}}, radius(cap.radius) {}

    // DAO's controller keeps a gap along the direction of motion. Adding that
    // gap to the radius instead changes the standing height on inclines.
    Sweep advance(b3Vec3 &p, b3Vec3 delta) const
    {
        Sweep sweep;
        const float length = b3Length(delta);
        if (length < settings::minMove) return sweep;
        const float distance = length + settings::controllerSkin;
        const auto direction = b3MulSV(1.0f / length, delta);
        const auto path = b3MulSV(distance, direction);
        // Box3D's cast target subtracts one linear slop from the total radius.
        const b3ShapeProxy shape{endpoints, 2, radius + B3_LINEAR_SLOP};
        Cast cast{shape, p, path};
        b3World_OverlapAABB(world, b3OffsetAABB(cast.bounds(), p), query(true), Cast::testShape, &cast);
        sweep = cast.best;
        if (sweep.hit) {
            const float allowed = std::max(0.f, sweep.fraction * distance - settings::controllerSkin);
            p = b3MulAdd(p, allowed, direction);
        } else {
            p = b3Add(p, delta);
        }
        return sweep;
    }

    Motion run(b3Vec3 origin, b3Vec3 horizontal, float step, bool constrained = false) const
    {
        b3Vec3 p = origin;
        const auto requested = horizontal;
        Motion result{};
        if (b3LengthSquared(horizontal) >= settings::minMove * settings::minMove) {
            if (!constrained && step && advance(p, {0, 0, step}).hit) {
                result.ceiling = true;
                return result;
            }
            const auto goal = b3Add(p, horizontal);
            for (int pass = 0; pass < 5; ++pass) {
                auto hit = advance(p, horizontal);
                if (!hit.hit) break;
                result.side = true;
                const auto remainder = b3Sub(goal, p);
                b3Vec3 n = hit.normal;
                if (b3LengthSquared(n) < .5f) break;
                if (constrained) n = b3Normalize({n.x, n.y, 0});
                const auto slide = b3MulSub(remainder, b3Dot(remainder, n), n);
                if (b3Dot(slide, horizontal) <= 0) break;
                horizontal = slide;
            }
        } else step = 0;
        const auto floor = advance(p, {0, 0, settings::downMove - step});
        const float limit = float(std::cos(settings::slopeAngle)) + Math::EPSILON;
        // On a steep mesh face, retry the horizontal sweep at the original
        // height and project the slide onto the horizontal plane.
        if (!constrained && step && floor.hit && floor.slope > 0 && floor.slope < limit)
            return run(origin, requested, step, true);
        result.normal = toGame(floor.normal);
        result.ground = floor.hit;
        result.center = toGame(p);
        return result;
    }
};
} // namespace

Motion move(b3WorldId world, settings::Capsule capsule, Vec3 center, float dx, float dy)
{
    if (!(capsule.radius > 0 && capsule.height > 0) || !std::isfinite(capsule.radius) ||
        !std::isfinite(capsule.height) || !std::isfinite(dx) || !std::isfinite(dy) ||
        !b3IsValidVec3(toBox(center)))
        throw std::invalid_argument("invalid creature move");
    const Controller mover(world, capsule);
    Motion result = mover.run(toBox(center), {dx, dy, 0}, settings::stepOffset);
    if (result.ceiling) {
        result = mover.run(toBox(center), {dx, dy, 0}, 0);
        result.retried = true;
    }
    return result;
}

} // namespace dao::collision::detail
