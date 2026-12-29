#include "bodies_internal.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::collision {
using namespace detail;
namespace {

bool locked(const JointAxis &axis) { return axis.motion == JointMotion::locked; }

bool fullyLocked(const JointOptions &options)
{
    return std::all_of(options.linear.begin(), options.linear.end(), locked) &&
           std::all_of(options.angular.begin(), options.angular.end(), locked);
}

bool valid(const JointAxis &a)
{
    return std::isfinite(a.lower) && std::isfinite(a.upper) && a.lower <= a.upper &&
           std::isfinite(a.position) && std::isfinite(a.velocity) &&
           std::isfinite(a.spring) && a.spring >= 0 && std::isfinite(a.damping) && a.damping >= 0 &&
           std::isfinite(a.maxForce) && a.maxForce >= 0 && std::isfinite(a.restitution) &&
           std::isfinite(a.hardness) && std::isfinite(a.limitSpring) && a.limitSpring >= 0 &&
           std::isfinite(a.limitDamping) && a.limitDamping >= 0;
}
} // namespace

JointId World::createJoint(const JointOptions &options)
{
    if (options.a == options.b || !std::isfinite(options.lower) || !std::isfinite(options.upper) ||
        !std::isfinite(options.cone) || !std::isfinite(options.length) || !std::isfinite(options.maxForce) ||
        !std::isfinite(options.maxTorque) || !std::isfinite(options.hertz) || options.hertz < 0 ||
        !std::isfinite(options.damping) || options.damping < 0 || (options.limit && options.lower > options.upper) ||
        (options.type == JointType::distance && (options.length <= 0 || (options.limit && options.lower < 0))))
        throw std::invalid_argument("invalid joint parameters");
    if (!std::isfinite(options.motorForce) || options.motorForce < 0 || !std::isfinite(options.motorSpeed) ||
        !std::isfinite(options.springTarget) || !std::isfinite(options.coneHardness) ||
        !std::isfinite(options.coneRestitution) || !std::isfinite(options.gearRatio) ||
        !std::all_of(options.linear.begin(), options.linear.end(), valid) ||
        !std::all_of(options.angular.begin(), options.angular.end(), valid))
        throw std::invalid_argument("invalid joint drive");
    if (options.type == JointType::pulley &&
        (!b3IsValidVec3(toBox(options.pulleyA)) || !b3IsValidVec3(toBox(options.pulleyB)) ||
         !std::isfinite(options.ratio) || options.ratio <= 0 || options.length < 0 ||
         !std::isfinite(options.stiffness) || options.stiffness < 0 || options.stiffness > 1))
        throw std::invalid_argument("invalid pulley");

    const auto a = transform(options.localA);
    const auto b = transform(options.localB);
    const auto body = [&](BodyId id) {
        if (id != noBody) return impl->get(id).body;
        // A shape-less, stationary body gives a genuine world anchor.
        if (B3_IS_NULL(impl->anchor)) {
            auto def = b3DefaultBodyDef();
            impl->anchor = b3CreateBody(impl->world, &def);
            if (B3_IS_NULL(impl->anchor)) throw std::runtime_error("Box3D world anchor creation failed");
        }
        return impl->anchor;
    };
    const auto first = body(options.a), second = body(options.b);
    const JointId id = impl->nextJoint++;
    auto &record = impl->joints.emplace(id, JointRecord{id, {}, options}).first->second;
    const auto setup = [&](b3JointDef &base) {
        base.bodyIdA = first;
        base.bodyIdB = second;
        base.localFrameA = a;
        base.localFrameB = b;
        base.collideConnected = options.collideConnected;
        base.userData = &record;
        if (options.maxForce > 0) base.forceThreshold = options.maxForce;
        if (options.maxTorque > 0) base.torqueThreshold = options.maxTorque;
    };
    const auto type = options.type == JointType::motion && fullyLocked(options) ? JointType::fixed : options.type;
    switch (type) {
    case JointType::fixed: {
        auto def = b3DefaultWeldJointDef();
        setup(def.base);
        def.linearHertz = def.angularHertz = options.hertz;
        def.linearDampingRatio = def.angularDampingRatio = options.damping;
        record.joint = b3CreateWeldJoint(impl->world, &def);
        break;
    }
    case JointType::spherical: {
        auto def = b3DefaultSphericalJointDef();
        setup(def.base);
        def.enableSpring = options.hertz > 0;
        def.hertz = options.hertz;
        def.dampingRatio = options.damping;
        def.enableTwistLimit = options.limit;
        def.lowerTwistAngle = options.lower;
        def.upperTwistAngle = options.upper;
        // Soft stops and restitution are handled by the angular impulse
        // pass below. The native cone solver accepts at most a right angle.
        def.enableConeLimit = options.cone >= 0 && options.cone <= .5f * B3_PI &&
                              options.coneRestitution == 0 && options.coneHardness >= 1;
        def.coneAngle = std::clamp(options.cone, 0.f, .5f * B3_PI);
        record.joint = b3CreateSphericalJoint(impl->world, &def);
        break;
    }
    case JointType::revolute: {
        auto def = b3DefaultRevoluteJointDef();
        setup(def.base);
        def.enableSpring = options.hertz > 0;
        def.hertz = options.hertz;
        def.dampingRatio = options.damping;
        def.enableLimit = options.limit;
        def.targetAngle = options.springTarget;
        def.enableMotor = options.motorForce > 0;
        def.motorSpeed = options.motorSpeed;
        def.maxMotorTorque = options.motorForce;
        def.lowerAngle = options.lower;
        def.upperAngle = options.upper;
        record.joint = b3CreateRevoluteJoint(impl->world, &def);
        break;
    }
    case JointType::prismatic: {
        auto def = b3DefaultPrismaticJointDef();
        setup(def.base);
        def.enableSpring = options.hertz > 0;
        def.hertz = options.hertz;
        def.dampingRatio = options.damping;
        def.enableLimit = options.limit;
        def.lowerTranslation = options.lower;
        def.upperTranslation = options.upper;
        record.joint = b3CreatePrismaticJoint(impl->world, &def);
        break;
    }
    case JointType::motion: {
        auto def = b3DefaultMotionLockJointDef();
        setup(def.base);
        def.lockLinearX = locked(options.linear[0]);
        def.lockLinearY = locked(options.linear[1]);
        def.lockLinearZ = locked(options.linear[2]);
        def.lockAngularXY = locked(options.angular[0]) && locked(options.angular[1]);
        record.joint = b3CreateMotionLockJoint(impl->world, &def);
        break;
    }
    case JointType::pulley: {
        // The spans share a single length budget. A filter joint handles
        // connected-body collision and ownership, while driveJoints solves
        // the rope constraint using the two anchors' point velocities.
        auto def = b3DefaultFilterJointDef();
        setup(def.base);
        record.joint = b3CreateFilterJoint(impl->world, &def);
        break;
    }
    case JointType::distance: {
        auto def = b3DefaultDistanceJointDef();
        setup(def.base);
        // Box3D applies range constraints in spring mode. Zero hertz
        // gives a free interval with hard stops at the two limits.
        def.enableSpring = options.limit || options.hertz > 0;
        def.hertz = options.hertz;
        def.dampingRatio = options.damping;
        def.length = options.length;
        if (options.limit) {
            def.enableLimit = true;
            def.minLength = options.lower;
            def.maxLength = options.upper;
            if (options.lower == options.upper)
                def.length = std::max(options.lower, B3_LINEAR_SLOP);
        }
        record.joint = b3CreateDistanceJoint(impl->world, &def);
        break;
    }
    }
    if (B3_IS_NULL(record.joint)) {
        impl->joints.erase(id);
        throw std::runtime_error("Box3D joint creation failed");
    }
    b3Joint_WakeBodies(record.joint);
    return id;
}

bool World::hasJoint(JointId id) const
{
    return impl->joints.count(id) != 0;
}

void World::removeJoint(JointId id) { impl->removeJoint(id); }

void World::Impl::removeJoint(JointId id)
{
    const auto entry = joints.find(id);
    if (entry == joints.end()) throw std::out_of_range("unknown joint");
    b3DestroyJoint(entry->second.joint, true);
    joints.erase(entry);
}

namespace {
// A scalar constraint on a pair of Box3D frames. Axis directions include
// their Jacobian signs and any ratio. The lever arms matter for an
// off-center pull on a ragdoll limb or pulley attachment.
struct Endpoint {
    b3BodyId body;
    b3Transform frame;
    b3Vec3 lever;
    b3Matrix3 inertia;
    float inverseMass;

    Endpoint(b3BodyId body, b3Transform local)
        : body(body), frame(b3MulTransforms(b3Body_GetTransform(body), local)),
          lever(b3Sub(frame.p, b3Body_GetWorldCenter(body))),
          inertia(b3Body_GetWorldInverseRotationalInertia(body)), inverseMass(b3Body_GetInverseMass(body))
    {
    }

    float inverse(b3Vec3 axis, bool angular) const
    {
        const auto moment = angular ? axis : b3Cross(lever, axis);
        const auto rotation = b3Dot(moment, b3MulMV(inertia, moment));
        return angular ? rotation : rotation + inverseMass * b3LengthSquared(axis);
    }

    float speed(b3Vec3 axis, bool angular) const
    {
        return b3Dot(axis, angular ? b3Body_GetAngularVelocity(body) : b3Body_GetWorldPointVelocity(body, frame.p));
    }

    void apply(b3Vec3 axis, float impulse, bool angular) const
    {
        if (inverseMass == 0 || impulse == 0) return;
        if (angular) b3Body_ApplyAngularImpulse(body, b3MulSV(impulse, axis), true);
        else b3Body_ApplyLinearImpulse(body, b3MulSV(impulse, axis), frame.p, true);
    }
};

struct PairSolver {
    Endpoint a, b;
    float dt;
    const JointOptions &options;
    bool broken = false;

    void apply(b3Vec3 first, b3Vec3 second, float impulse, bool angular)
    {
        const float threshold = angular ? options.maxTorque : options.maxForce;
        if (threshold > 0 && std::abs(impulse) >= threshold * dt) broken = true;
        if (broken) return;
        a.apply(first, impulse, angular);
        b.apply(second, impulse, angular);
    }

    void axis(const JointAxis &drive, b3Vec3 direction, float value, bool angular)
    {
        if (drive.motion == JointMotion::free && drive.spring == 0 && drive.damping == 0) return;
        const auto opposite = b3Neg(direction);
        const float inverse = a.inverse(opposite, angular) + b.inverse(direction, angular);
        if (inverse <= 0) return;
        const float velocity = a.speed(opposite, angular) + b.speed(direction, angular);
        // Implicit spring-damper integration avoids explosive impulses from
        // stiff authored drives, especially with low-mass limbs.
        const auto spring = [&](float stiffness, float damping, float error, float speed) {
            const float damp = damping + dt * stiffness;
            return -dt * (stiffness * error + damp * speed) / (1 + inverse * dt * damp);
        };
        const auto cap = drive.maxForce * dt;
        float impulse = std::clamp(spring(drive.spring, drive.damping, value - drive.position,
                                         velocity - drive.velocity), -cap, cap);
        if (drive.motion != JointMotion::free) {
            const float lower = locked(drive) ? 0 : drive.lower;
            const float upper = locked(drive) ? 0 : drive.upper;
            const float speed = velocity + impulse * inverse;
            const float predicted = value + speed * dt;
            if (predicted < lower || predicted > upper) {
                const float bound = std::clamp(predicted, lower, upper);
                const float error = value - bound;
                if (drive.limitSpring > 0) {
                    impulse += spring(drive.limitSpring, drive.limitDamping, error, speed);
                } else {
                    const float hardness = std::clamp(drive.hardness, 0.f, 1.f);
                    const float rebound = std::clamp(drive.restitution, 0.f, 1.f);
                    const bool outside = value < lower || value > upper;
                    const float correction = (outside ? .25f : 1.f) * error / dt;
                    const float bounce = (predicted - bound) * speed > 0 ? rebound * speed : 0.f;
                    impulse -= hardness * (speed + correction + bounce) / inverse;
                }
            }
        }
        apply(opposite, direction, impulse, angular);
    }

    void pulley()
    {
        const auto spanA = b3Sub(a.frame.p, toBox(options.pulleyA));
        const auto spanB = b3Sub(b.frame.p, toBox(options.pulleyB));
        const auto first = b3Normalize(spanA);
        const auto second = b3MulSV(options.ratio, b3Normalize(spanB));
        const float inverseA = a.inverse(first, false);
        const float inverseB = b.inverse(second, false);
        if (inverseA + inverseB <= 0) return;
        const float speedA = a.speed(first, false);
        const float speedB = b.speed(second, false);
        const float error = b3Length(spanA) + options.ratio * b3Length(spanB) - options.length;
        const float correction = (error < 0 && !options.rigid ? 1.f : .25f) * error / dt;
        float impulse = -options.stiffness * (speedA + speedB + correction) / (inverseA + inverseB);
        if (!options.rigid) impulse = std::min(impulse, 0.f);
        apply(first, second, impulse, false);
        if (options.motorForce <= 0 || inverseA <= 0 || inverseB <= 0) return;
        // Pull rope through the guides, preserving the weighted span sum.
        const float speed = a.speed(first, false);
        if (options.freeSpin && speed * options.motorSpeed >= options.motorSpeed * options.motorSpeed) return;
        const float cap = options.motorForce * dt;
        const float motor = std::clamp((options.motorSpeed - speed) / inverseA, -cap, cap);
        apply(first, b3MulSV(-inverseA / inverseB, second), motor, false);
    }

    // D6 gives the limited translations one shared radius. Swing uses
    // the same construction with a separate radius per transverse axis.
    // Solve against the tangent plane at the predicted boundary point
    // so diagonal motion has the same travel budget as axial motion.
    void coupledStop(const std::array<JointAxis, 3> &limits, const b3Vec3 *directions,
                     const float *values, bool angular)
    {
        const int count = angular ? 2 : 3;
        float gradient[3]{}, metric = 0, norm2 = 0;
        for (int i = 0; i < count; ++i) {
            const auto &stop = limits[i];
            if (stop.motion != JointMotion::limited) continue;
            const float speed = b.speed(directions[i], angular) - a.speed(directions[i], angular);
            const float scaled = (values[i] + dt * speed) / stop.upper;
            metric += scaled * scaled;
            gradient[i] = scaled / stop.upper;
            norm2 += gradient[i] * gradient[i];
        }
        if (metric <= 1 || norm2 <= 0) return;
        const float norm = std::sqrt(norm2);
        JointAxis stop;
        stop.motion = JointMotion::limited;
        stop.upper = std::sqrt(metric) / norm;
        stop.lower = -stop.upper;
        stop.hardness = 0;
        float value = 0;
        b3Vec3 normal{};
        for (int i = 0; i < count; ++i) {
            const float component = gradient[i] / norm;
            normal = b3MulAdd(normal, component, directions[i]);
            value += values[i] * component;
            const float weight = component * component;
            stop.hardness += weight * limits[i].hardness;
            stop.restitution += weight * limits[i].restitution;
            stop.limitSpring += weight * limits[i].limitSpring;
            stop.limitDamping += weight * limits[i].limitDamping;
        }
        axis(stop, normal, value, angular);
    }

    void driveRotation(b3Quat relative, const b3Vec3 *directions)
    {
        const auto &drives = options.angular;
        const b3Vec3 rotation{drives[0].position, drives[1].position, drives[2].position};
        const float length = b3Length(rotation);
        // Invert the authored rotation-vector conversion at full precision.
        // A persistent target bias would keep waking a settled limb.
        const float scale = length > 1.e-7f ? std::sin(.5f * length) / length : .5f;
        const b3Quat target{b3MulSV(scale, rotation), std::cos(.5f * length)};
        const auto error = b3MulQuat(relative, b3Conjugate(target));
        float angle;
        const auto direction = b3GetAxisAngle(&angle, error.s < 0 ? b3NegateQuat(error) : error);
        const float components[]{direction.x, direction.y, direction.z};
        for (int i = 0; i < 3; ++i) {
            if (locked(drives[i])) continue;
            auto drive = drives[i];
            drive.motion = JointMotion::free;
            drive.position = 0;
            axis(drive, directions[i], components[i] * angle, true);
        }
    }

    void motion()
    {
        const auto axes = b3MakeMatrixFromQuat(a.frame.q);
        const b3Vec3 directions[]{axes.cx, axes.cy, axes.cz};
        const auto separation = b3Sub(b.frame.p, a.frame.p);
        const auto relative = b3InvMulQuat(a.frame.q, b.frame.q);
        const auto twist = b3NormalizeQuat({{0, 0, relative.v.z}, relative.s});
        const auto swing = b3MulQuat(relative, b3Conjugate(twist));
        float angle;
        const auto swingAxis = b3GetAxisAngle(&angle, swing);
        const float angles[]{angle * swingAxis.x, angle * swingAxis.y, b3GetTwistAngle(twist)};
        const float travel[]{b3Dot(axes.cx, separation), b3Dot(axes.cy, separation), b3Dot(axes.cz, separation)};
        const auto symmetric = [](const JointAxis &limit) {
            return limit.motion == JointMotion::limited && limit.upper > 1.e-6f && limit.lower == -limit.upper;
        };
        const auto &linear = options.linear;
        const bool coupledTravel = std::count_if(linear.begin(), linear.end(), symmetric) > 1 &&
            std::all_of(linear.begin(), linear.end(), [&](const JointAxis &axis) {
                return axis.motion != JointMotion::limited || symmetric(axis);
            });
        const bool coupledSwing = symmetric(options.angular[0]) && symmetric(options.angular[1]);
        const bool nativeSwingLock = locked(options.angular[0]) && locked(options.angular[1]);
        if (options.slerpDrive) driveRotation(relative, directions);
        for (int i = 0; i < 3; ++i) {
            if (!locked(linear[i])) {
                auto drive = linear[i];
                if (coupledTravel) drive.motion = JointMotion::free;
                axis(drive, directions[i], travel[i], false);
            }
            if (i == 2 || !nativeSwingLock) {
                auto drive = options.angular[i];
                if (options.slerpDrive) drive.spring = drive.damping = 0;
                if (coupledSwing && i != 2) drive.motion = JointMotion::free;
                axis(drive, directions[i], angles[i], true);
            }
        }
        if (coupledTravel) coupledStop(linear, directions, travel, false);
        if (coupledSwing) coupledStop(options.angular, directions, angles, true);
        if (options.cone >= 0 && (options.coneRestitution > 0 || options.coneHardness < 1 ||
                                  options.cone > .5f * B3_PI)) {
            JointAxis cone;
            cone.motion = JointMotion::limited;
            cone.lower = -options.cone;
            cone.upper = options.cone;
            cone.restitution = options.coneRestitution;
            cone.hardness = options.coneHardness;
            axis(cone, b3RotateVector(a.frame.q, swingAxis), angle, true);
        }
        if (options.gearRatio != 0) {
            const auto second = b3MulSV(options.gearRatio, b3RotateVector(b.frame.q, b3Vec3_axisZ));
            const auto inverse = a.inverse(axes.cz, true) + b.inverse(second, true);
            const auto speed = a.speed(axes.cz, true) + b.speed(second, true);
            if (inverse > 0) apply(axes.cz, second, -speed / inverse, true);
        }
    }
};
} // namespace

void World::Impl::driveJoints(float seconds)
{
    const size_t first = broken.size();
    for (auto &[id, record] : joints) {
        const auto &o = record.options;
        if (fullyLocked(o)) continue;
        const bool freeMotor = o.type == JointType::revolute && o.freeSpin && o.motorForce > 0;
        if (!freeMotor && o.type != JointType::motion && o.type != JointType::pulley &&
            o.type != JointType::spherical) continue;
        const auto a = b3Joint_GetBodyA(record.joint);
        const auto b = b3Joint_GetBodyB(record.joint);
        if (!b3Body_IsEnabled(a) || !b3Body_IsEnabled(b)) continue;
        PairSolver solver{{a, b3Joint_GetLocalFrameA(record.joint)},
                          {b, b3Joint_GetLocalFrameB(record.joint)}, seconds, o};
        if (freeMotor) {
            const auto axis = b3RotateVector(solver.a.frame.q, b3Vec3_axisZ);
            const auto speed = solver.b.speed(axis, true) - solver.a.speed(axis, true);
            b3RevoluteJoint_EnableMotor(record.joint, speed * o.motorSpeed < o.motorSpeed * o.motorSpeed);
        } else if (o.type == JointType::pulley) solver.pulley();
        else solver.motion();
        if (solver.broken) broken.push_back(id);
    }
    for (size_t i = first; i < broken.size(); ++i) removeJoint(broken[i]);
}

void World::Impl::checkJoints()
{
    const auto pending = b3World_GetJointEvents(world);
    const size_t first = broken.size();
    for (int i = 0; i < pending.count; ++i) {
        const auto &event = pending.jointEvents[i];
        broken.push_back(static_cast<const JointRecord *>(event.userData)->id);
    }
    // Destroying a joint invalidates Box3D's event buffer.
    for (size_t i = first; i < broken.size(); ++i) removeJoint(broken[i]);
}

const std::vector<JointId> &World::brokenJoints() const { return impl->broken; }

} // namespace dao::collision
