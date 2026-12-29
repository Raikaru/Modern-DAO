#include "bodies_internal.h"
#include "queries.h"
#include <Math/MathEpsilon.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::collision {
using namespace detail;
namespace {
struct CampaignMover {
    const World &world;
    const ControllerSettings &config;
    const QueryFilter &filter;
    b3Vec3 up, position;
    std::vector<ControllerHit> *hits;
    Motion result{};

    b3Vec3 horizontal(b3Vec3 v) const { return b3MulSub(v, b3Dot(v, up), up); }

    QueryShape shape() const
    {
        if (config.kind == Kind::box) {
            Pose pose;
            pose.position = toGame(position);
            return QueryShape::box(pose, config.extents);
        }
        const auto axis = b3MulSV(.5f * config.height, up);
        return QueryShape::capsule(toGame(b3Sub(position, axis)), toGame(b3Add(position, axis)), config.radius);
    }

    // A teleport, resize or moving obstacle can leave the controller inside
    // geometry. Re-query after each correction so two faces of one mesh can
    // both contribute, and bound the work for an impossible fit.
    void recover()
    {
        for (int pass = 0; pass < 6; ++pass) {
            const auto contacts = overlap(world, shape(), filter);
            const auto deepest = std::max_element(contacts.begin(), contacts.end(),
                [](const QueryHit &a, const QueryHit &b) { return a.penetration < b.penetration; });
            if (deepest == contacts.end() || deepest->penetration <= 1.e-5f) break;
            const auto normal = toBox(deepest->normal);
            const auto distance = deepest->penetration + std::max(.0001f, config.skin);
            if (hits) hits->push_back({*deepest, deepest->normal, distance});
            position = b3MulAdd(position, distance, normal);
            const float slope = b3Dot(normal, up);
            if (slope <= -config.slopeLimit && slope < 0) result.ceiling = true;
            else if (slope < config.slopeLimit || slope <= 0) result.side = true;
        }
    }

    // Clearance is along the travel direction. Expanding the radius by
    // skin instead would raise the standing height on an incline.
    std::optional<QueryHit> advance(b3Vec3 delta, bool probe = false)
    {
        float length = 0;
        const auto direction = b3GetLengthAndNormalize(&length, delta);
        if (!length || (!probe && length < config.minDistance)) return {};
        const auto path = b3MulSV(length + config.skin, direction);
        const auto hit = blockingSweep(world, shape(), toGame(path), filter, !config.recoverOverlaps);
        if (hit) {
            if (hits) hits->push_back({*hit, toGame(direction), probe ? 0.f : length});
            if (!probe) position = b3MulAdd(position, std::max(0.f, hit->distance - config.skin), direction);
        } else if (!probe) {
            position = b3Add(position, delta);
        }
        return hit;
    }

    enum class Pass { level, raised, constrained };

    b3Vec3 supportPoint(const QueryHit &floor, b3Vec3 raised) const
    {
        if (floor.kind != Kind::box) return toBox(floor.point);
        // The campaign tests step height against the nearest box point at
        // the start of descent. On an incline the eventual sweep contact is
        // farther downhill and can incorrectly allow a climb. Clamp in the
        // child's own frame to retain the true height at a finite ledge.
        const auto &actor = world.actor(floor.info.body);
        const auto &box = actor.shapes[floor.info.shape];
        const auto pose = b3MulTransforms(transform(actor.pose), transform(box.local));
        const auto bottom = b3MulSub(raised, .5f * config.height, up);
        const auto local = b3InvTransformPoint(pose, bottom);
        const auto half = toBox(box.extents);
        return b3TransformPoint(pose, b3Clamp(local, b3Neg(half), half));
    }

    void slide(b3Vec3 horizontalMove, Pass mode)
    {
        auto goal = b3Add(position, horizontalMove);
        auto delta = horizontalMove;
        for (int pass = 0; pass < 5; ++pass) {
            const auto hit = advance(delta);
            if (!hit) break;
            result.side = true;
            auto n = toBox(hit->normal);
            if (config.kind == Kind::capsule && config.capsuleSlideOffset > 0 &&
                (hit->kind == Kind::mesh || hit->kind == Kind::box)) {
                // The original capsule slides slightly away from a flat
                // wall. The radial offset acts along the incoming direction
                // and scales with incidence. It is independent of skin.
                const auto d = b3Normalize(delta);
                n = b3Normalize(b3MulAdd(b3MulSV(config.radius, n), config.capsuleSlideOffset * b3Dot(n, d), d));
            }
            const float slope = b3Dot(toBox(hit->faceNormal), up);
            // At a rounded edge the separation normal can be much
            // steeper than the surface. A raised capsule can slide over
            // that edge subject to the step-height test below. A mesh
            // supplies the actual face slope, even at a shared edge.
            const bool checkSlope = hit->kind == Kind::mesh || mode != Pass::raised || config.kind != Kind::capsule;
            if (mode == Pass::constrained || (checkSlope && slope < config.slopeLimit) || b3Dot(n, up) <= 0)
                n = b3Normalize(horizontal(n));
            if (b3LengthSquared(n) < .5f) break;
            const auto remainder = b3Sub(goal, position);
            const auto tangent = b3MulSub(remainder, b3Dot(remainder, n), n);
            if (b3Dot(tangent, horizontalMove) <= 0 || b3Dot(tangent, delta) <= 0) break;
            delta = tangent;
            // A second wall can only redirect the remaining movement.
            // Reusing the original goal restores travel the first wall blocked.
            goal = b3Add(position, delta);
        }
    }

    void run(b3Vec3 delta)
    {
        if (config.recoverOverlaps) recover();
        const auto start = position;
        const float vertical = b3Dot(delta, up);
        const auto lateral = horizontal(delta);
        const bool moving = b3LengthSquared(lateral) > 0 && b3Length(lateral) >= config.minDistance;
        float step = moving && vertical <= 0 && config.step >= config.minDistance ? config.step : 0;
        if (vertical > 0) {
            if (advance(b3MulSV(vertical, up))) result.ceiling = true;
        } else if (step > 0 && advance(b3MulSV(step, up))) {
            // The game retries from the original position with stepping
            // disabled. Never leave the center raised by a failed attempt.
            result.ceiling = true;
            position = start;
            step = 0;
        }
        const auto beforeSlide = hits ? hits->size() : 0;
        const bool initialSide = result.side;
        if (moving) slide(lateral, step > 0 ? Pass::raised : Pass::level);
        if (vertical <= 0) {
            auto descend = [&](float distance) {
                if (distance > 0 && distance >= config.minDistance) return advance(b3MulSV(-distance, up));
                return advance(b3MulSV(-.0001f, up), true);
            };
            const auto raised = position;
            auto floor = descend(step - vertical);
            // A rounded tip can catch the upper edge of a wall, even
            // when the step would not clear it. Limit the support point
            // to the bottom of the raised capsule, before adding skin.
            const bool tooHigh = step > 0 && floor && config.kind == Kind::capsule &&
                b3Dot(b3Sub(supportPoint(*floor, raised), start), up) >
                    step - .5f * config.height - config.radius + 1.e-5f;
            const bool steep = floor && floor->kind == Kind::mesh &&
                b3Dot(toBox(floor->faceNormal), up) < config.slopeLimit;
            if (step > 0 && (tooHigh || steep)) {
                // Repeat the lateral pass at ground level, without
                // converting horizontal input into upward travel.
                position = start;
                if (hits) hits->resize(beforeSlide);
                result.side = initialSide;
                result.retried = true;
                slide(lateral, Pass::constrained);
                floor = descend(vertical < 0 ? step - vertical : 0);
            }
            if (floor) {
                result.ground = true;
                result.normal = floor->normal;
            }
        }
        result.center = toGame(position);
    }
};
} // namespace

ControllerSettings ControllerSettings::campaign()
{
    ControllerSettings config;
    config.slopeLimit = float(std::cos(port::physics::slopeAngle)) + Math::EPSILON;
    config.capsuleSlideOffset = .01f;
    config.recoverOverlaps = false;
    return config;
}

static Motion move(const World &world, const ControllerSettings &config, Vec3 center, Vec3 displacement,
                   const QueryFilter &filter, std::vector<ControllerHit> *hits)
{
    const auto nonnegative = [](float value) { return std::isfinite(value) && value >= 0; };
    if ((config.kind != Kind::box && config.kind != Kind::capsule) ||
        (config.kind == Kind::capsule && (!nonnegative(config.height) ||
                                         !std::isfinite(config.radius) || !(config.radius > 0))) ||
        config.upAxis < 0 || config.upAxis > 2 || !nonnegative(config.skin) ||
        !nonnegative(config.step) || !nonnegative(config.minDistance) || !nonnegative(config.capsuleSlideOffset) ||
        !nonnegative(config.slopeLimit) || config.slopeLimit > 1 ||
        !b3IsValidVec3(toBox(center)) || !std::isfinite(b3LengthSquared(toBox(displacement))))
        throw std::invalid_argument("invalid controller move");
    const auto up = config.upAxis == 0 ? b3Vec3_axisX : config.upAxis == 1 ? b3Vec3_axisY : b3Vec3_axisZ;
    CampaignMover mover{world, config, filter, up, toBox(center), hits};
    mover.run(toBox(displacement));
    return mover.result;
}

ControllerMotion moveController(const World &world, const ControllerSettings &config, Vec3 center, Vec3 displacement,
                                const QueryFilter &filter)
{
    ControllerMotion result;
    static_cast<Motion &>(result) = move(world, config, center, displacement, filter, &result.hits);
    return result;
}

Motion moveControllerSummary(const World &world, const ControllerSettings &config, Vec3 center, Vec3 displacement,
                             const QueryFilter &filter)
{
    return move(world, config, center, displacement, filter, nullptr);
}

// The standalone viewer uses the same controller as CCCreature. It owns
// the downward displacement and the second attempt under a low ceiling.
Motion World::move(port::physics::Capsule capsule, Vec3 center, float dx, float dy) const
{
    namespace settings = port::physics;
    if (!(capsule.height > 0)) throw std::invalid_argument("invalid creature height");
    auto config = ControllerSettings::campaign();
    config.radius = capsule.radius;
    config.height = capsule.height;
    QueryFilter filter;
    filter.groups = settings::movementMask;
    filter.include = settings::movementMask;
    filter.triggers = false;
    const Vec3 displacement{dx, dy, settings::downMove};
    Motion result = moveControllerSummary(*this, config, center, displacement, filter);
    const bool ceiling = result.ceiling;
    if (ceiling) {
        config.step = 0;
        result = moveControllerSummary(*this, config, center, displacement, filter);
    }
    result.retried = ceiling;
    return result;
}

} // namespace dao::collision
