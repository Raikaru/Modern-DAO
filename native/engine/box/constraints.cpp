#include "PCH/PhysicsPCH.h"
#include "Multithreading/ScopedLock.h"
#include "Physics/Joint.h"
#include "Physics/CylindricalJointPrototype.h"
#include "Physics/D6JointPrototype.h"
#include "Physics/DistanceJointPrototype.h"
#include "Physics/FixedJointPrototype.h"
#include "Physics/PointInPlaneJointPrototype.h"
#include "Physics/PointOnLineJointPrototype.h"
#include "Physics/PrismaticJointPrototype.h"
#include "Physics/PulleyJointPrototype.h"
#include "Physics/RevoluteJointPrototype.h"
#include "Physics/SphericalJointPrototype.h"
#include "Physics/PhysicsActor.h"
#include "Physics/PhysicsObject.h"
#include "Physics/PhysicsScene.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cwchar>
#include <stdexcept>

namespace Physics {
namespace {
using namespace dao::collision;
constexpr float twoPi = 6.283185307179586f;

Vec3 vector(const Vector3f &v) { return {v.x, v.y, v.z}; }

Vector3f unit(const Vector3f &v, const Vector3f &fallback)
{
    const auto length2 = v.Dot(v);
    return length2 > 1.e-12f ? v * (1.f / std::sqrt(length2)) : fallback;
}

// .phy stores a principal axis and a normal, which can contain a little
// rounding error. Rebuild a right-handed basis before handing it to Box3D.
Pose frame(const Vector3f &anchor, const Vector3f &axis, const Vector3f &normal, bool slide)
{
    const auto z = unit(axis, Vector3f::UnitZ());
    const auto fallback = std::abs(z.x) < .9f ? Vector3f::UnitX() : Vector3f(0, 1, 0);
    const auto y = unit(z.Cross(normal), unit(z.Cross(fallback), Vector3f(0, 1, 0)));
    const auto x = y.Cross(z);
    if (slide) return {vector(z), vector(x), vector(y), vector(anchor)};
    return {vector(x), vector(y), vector(z), vector(anchor)};
}

Joint *connect(const JointPrototype &source, PhysicsActor *a, PhysicsActor *b, JointOptions options)
{
    if (!a || !a->scene || a == b || (b && b->scene != a->scene)) return nullptr;
    Multithreading::ScopedLock lock(&a->scene->mutex, true);
    auto &world = a->scene->simulation;
    if (!world.hasBody(a->body) || (b && !world.hasBody(b->body))) return nullptr;
    options.a = a->body;
    options.b = b ? b->body : noBody;
    const bool slide = options.type == JointType::prismatic;
    options.localA = frame(source.localAnchorA, source.localAxisA, source.localNormalA, slide);
    options.localB = frame(source.localAnchorB, source.localAxisB, source.localNormalB, slide);
    options.collideConnected = source.collisionEnabled;
    if (std::isfinite(source.maxForce)) options.maxForce = source.maxForce;
    if (std::isfinite(source.maxTorque)) options.maxTorque = source.maxTorque;
    try {
        return new Joint(*a->scene, options);
    } catch (const std::invalid_argument &) {
        // The game's CreateJoint contract rejects invalid descriptors.
        return nullptr;
    }
}

void motor(JointOptions &options, const JointMotor &motor)
{
    if (motor.maxForce > 0 && std::isfinite(motor.velocity)) {
        options.motorSpeed = motor.velocity;
        options.motorForce = std::min(motor.maxForce, FLT_MAX);
        options.freeSpin = motor.freeSpin;
    }
}

void spring(JointOptions &options, float stiffness, float damping, float target)
{
    if (stiffness <= 0) return;
    const float omega = std::sqrt(stiffness);
    options.hertz = omega / twoPi;
    options.damping = std::max(damping, 0.f) / (2 * omega);
    options.springTarget = target;
}

void drive(JointAxis &axis, const D6JointPrototype::Drive &d, float position, float velocity)
{
    if (!d.type) return;
    if (d.type & 1) axis.spring = std::max(d.spring, 0.f);
    axis.damping = std::max(d.damping, 0.f);
    axis.position = position;
    if (d.type & 2) axis.velocity = velocity;
    axis.maxForce = std::clamp(d.forceLimit, 0.f, FLT_MAX);
}

void motion(JointAxis &axis, int mode, const D6JointPrototype::SoftLimit &limit,
            const D6JointPrototype::SoftLimit *low = nullptr)
{
    if (mode == 0) axis.motion = JointMotion::locked;
    if (mode != 1) return;
    axis.motion = JointMotion::limited;
    axis.lower = low ? low->value : -limit.value;
    axis.upper = limit.value;
    axis.restitution = limit.restitution;
    axis.limitSpring = limit.spring;
    axis.limitDamping = limit.damping;
}

Vec3 orientation(const Quaternion &q)
{
    const float n = std::sqrt(q.x*q.x + q.y*q.y + q.z*q.z);
    if (n < 1.e-7f) return {};
    const auto scale = 2.f * std::atan2(n, std::abs(q.w)) / n * (q.w < 0 ? -1.f : 1.f);
    return {q.x * scale, q.y * scale, q.z * scale};
}
} // namespace

Joint::Joint(PhysicsScene &scene, const dao::collision::JointOptions &options)
    : scene(scene), options(options), id(scene.simulation.createJoint(options))
{
}

Joint::~Joint()
{
    Multithreading::ScopedLock lock(&scene.mutex, true);
    if (scene.simulation.hasJoint(id)) scene.simulation.removeJoint(id);
}

void Joint::GetActors(IPhysicsActor **a, IPhysicsActor **b)
{
    Multithreading::ScopedLock lock(&scene.mutex, true);
    const bool live = scene.simulation.hasJoint(id);
    *a = live ? scene.Owner(options.a).actor : nullptr;
    *b = live && options.b != noBody ? scene.Owner(options.b).actor : nullptr;
}

const wchar_t *Joint::SetProperty(ECBase::ECString &name, const ECBase::ECString &value)
{
    Multithreading::ScopedLock lock(&scene.mutex, true);
    if (!scene.simulation.hasJoint(id)) return L"Joint not initialized";
    auto next = options;
    float *field = nullptr;
    if (next.type == JointType::distance) {
        if (name == L"dist_min") field = &next.lower;
        if (name == L"dist_max") field = &next.upper;
    } else if (next.type == JointType::revolute) {
        if (name == L"angle_min") field = &next.lower;
        if (name == L"angle_max") field = &next.upper;
    } else if (next.type == JointType::spherical) {
        if (name == L"swing_value") field = &next.cone;
        if (name == L"swing_restitution") field = &next.coneRestitution;
        if (name == L"swing_hardness") field = &next.coneHardness;
        if (name == L"twist_angle_min") field = &next.lower;
        if (name == L"twist_angle_max") field = &next.upper;
    }
    if (!field) return L"Wrong property";
    wchar_t *end = nullptr;
    const auto number = std::wcstof(value.c_str(), &end);
    if (end == value.c_str() || !std::isfinite(number)) return L"Wrong arguments";
    *field = number;
    if (field == &next.lower || field == &next.upper) next.limit = true;
    try {
        const auto replacement = scene.simulation.createJoint(next);
        scene.simulation.removeJoint(id);
        id = replacement;
        options = next;
    } catch (const std::invalid_argument &) {
        return L"Wrong arguments";
    }
    return L"Success";
}

void PhysicsActor::CreateJoints()
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    for (auto *prototype : jointPrototypes) {
        if (!prototype) continue;
        PhysicsActor *other = nullptr;
        if (!prototype->name.empty()) {
            if (!object) continue;
            if (object->owner) other = object->FindActorBySimulatableNodeName(&prototype->name);
            if (!other) other = object->FindActorByName(prototype->name);
            if (!other) continue;
        }
        if (auto *joint = prototype->CreateJoint(this, other)) joints.push_back(joint);
    }
    jointPrototypes.clear();
}

void PhysicsActor::GetJointsWithActor(IPhysicsActor *other, ECBase::ECDynArray<IPhysicsJoint *> &out)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    for (auto *joint : joints) {
        IPhysicsActor *a, *b;
        joint->GetActors(&a, &b);
        if (a && (a == other || b == other)) out.push_back(joint);
    }
}

Joint *FixedJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    return connect(*this, a, b, {});
}

Joint *PrismaticJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::prismatic;
    return connect(*this, a, b, joint);
}

Joint *PointInPlaneJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::motion;
    joint.linear[2].motion = JointMotion::locked;
    return connect(*this, a, b, joint);
}

Joint *PointOnLineJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::motion;
    joint.linear[0].motion = joint.linear[1].motion = JointMotion::locked;
    return connect(*this, a, b, joint);
}

Joint *CylindricalJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::motion;
    joint.linear[0].motion = joint.linear[1].motion = JointMotion::locked;
    joint.angular[0].motion = joint.angular[1].motion = JointMotion::locked;
    return connect(*this, a, b, joint);
}

Joint *DistanceJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::distance;
    const auto flags = GetFlags();
    joint.limit = true;
    joint.lower = (flags & 2) ? minDistance : 0;
    joint.upper = (flags & 1) ? maxDistance : FLT_MAX;
    if (flags & 4) {
        Physics::spring(joint, spring.x, spring.y, spring.z);
        joint.length = std::max(.0001f, spring.z);
    }
    return connect(*this, a, b, joint);
}

Joint *RevoluteJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::revolute;
    const auto flags = GetFlags();
    joint.limit = (flags & 1) != 0;
    joint.lower = lowLimit.value;
    joint.upper = highLimit.value;
    if (flags & 2) Physics::motor(joint, motor);
    if (flags & 4) Physics::spring(joint, spring.x, spring.y, spring.z);
    return connect(*this, a, b, joint);
}

Joint *SphericalJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::spherical;
    const auto flags = GetFlags();
    joint.limit = (flags & 1) != 0;
    joint.lower = twist.low.value;
    joint.upper = twist.high.value;
    if (flags & 2) {
        joint.cone = swingLimit.value;
        joint.coneHardness = swingLimit.hardness;
        joint.coneRestitution = swingLimit.restitution;
    }
    const auto applySpring = [](JointAxis &axis, const Spring &s) {
        axis.spring = s.spring;
        axis.damping = s.damper;
        axis.position = s.targetValue;
    };
    if (flags & 4) applySpring(joint.angular[2], springs.twist);
    if (flags & 8) {
        applySpring(joint.angular[0], springs.swing);
        applySpring(joint.angular[1], springs.swing);
    }
    if (flags & 16) spring(joint, springs.joint.spring, springs.joint.damper, springs.joint.targetValue);
    return connect(*this, a, b, joint);
}

Joint *PulleyJointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::pulley;
    joint.pulleyA = vector(pulleyA);
    joint.pulleyB = vector(pulleyB);
    joint.ratio = ratio;
    joint.length = distance;
    joint.stiffness = stiffness;
    const auto flags = GetFlags();
    joint.rigid = (flags & 1) != 0;
    if (flags & 2) Physics::motor(joint, motor);
    return connect(*this, a, b, joint);
}

Joint *D6JointPrototype::CreateJoint(PhysicsActor *a, PhysicsActor *b)
{
    JointOptions joint;
    joint.type = JointType::motion;
    // The first serialized axis is twist, stored along the joint frame's
    // up vector. Map the D6 X/Y/Z drives to frame Z/X/Y consistently.
    motion(joint.linear[2], xMotion, linearLimit);
    motion(joint.linear[0], yMotion, linearLimit);
    motion(joint.linear[1], zMotion, linearLimit);
    motion(joint.angular[0], swing1Motion, swing1Limit);
    motion(joint.angular[1], swing2Motion, swing2Limit);
    motion(joint.angular[2], twistMotion, twistHigh, &twistLow);
    drive(joint.linear[2], xDrive, drivePosition.x, driveLinearVelocity.x);
    drive(joint.linear[0], yDrive, drivePosition.y, driveLinearVelocity.y);
    drive(joint.linear[1], zDrive, drivePosition.z, driveLinearVelocity.z);
    if (GetFlags() & 2) joint.gearRatio = gearRatio;
    joint.slerpDrive = (GetFlags() & 1) != 0;
    const auto angles = orientation(driveOrientation);
    const auto &twist = joint.slerpDrive ? slerpDrive : twistDrive;
    const auto &swing = joint.slerpDrive ? slerpDrive : swingDrive;
    drive(joint.angular[2], twist, angles.x, driveAngularVelocity.x);
    drive(joint.angular[0], swing, angles.y, driveAngularVelocity.y);
    drive(joint.angular[1], swing, angles.z, driveAngularVelocity.z);
    return connect(*this, a, b, joint);
}
} // namespace Physics
