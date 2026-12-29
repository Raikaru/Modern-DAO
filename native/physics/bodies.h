#pragma once

#include "area.h"
#include <Port/PhysicsSettings.h>
#include <array>
#include <limits>

namespace dao::collision {

// Body and joint IDs belong to one world. Removing a body never renumbers
// another body. Shape indices are relative to Actor::shapes.
using BodyId = size_t;
using JointId = size_t;
constexpr BodyId noBody = SIZE_MAX;
constexpr JointId noJoint = SIZE_MAX;

enum class BodyType { fixed, dynamic, kinematic };

// Actor flags shared by serialized PC data and live actor filters.
constexpr std::uint32_t actorDisableContact = 1, actorDisableResponse = 2;

struct BodyOptions {
    BodyType type = BodyType::fixed;
    Vec3 velocity{}, angularVelocity{};
    float density = 1, mass = 0; // zero mass selects the computed compound mass
    float linearDamping = 0, angularDamping = 0, gravityScale = 1;
    bool asleep = false, allowSleep = true;
    bool fixedRotation = false, enabled = true;
    float friction = port::physics::friction, restitution = port::physics::restitution;
    std::uint32_t actorGroup = 0, actorFlags = 0;
};

struct BodyState {
    Vec3 position{}, velocity{};
    bool asleep = false;
    Pose pose;
    Vec3 angularVelocity{};
    float mass = 0;
    BodyType type = BodyType::fixed;
    bool enabled = true;
};

struct ShapeInfo {
    BodyId body = noBody;
    size_t shape = 0;
    BodyType type = BodyType::fixed;
    Kind kind = Kind::box;
    std::int32_t objectId = -1, roomId = -1, soundMaterial = -1;
    std::uint32_t mask = 0, group = 0, flags = 0, material = 0;
    float volume = 0;
    bool emitter = false, hasUserData = true;
    std::uint32_t actorGroup = 0, actorFlags = 0;
};

enum class EventType { contactBegin, contactStay, contactEnd, triggerEnter, triggerStay, triggerLeave };

struct TriggerMotion {
    Vec3 position{}, velocity{};
};

// Events carry snapshots. In a trigger event a is always the sensor.
// For contacts the normal points from a to b and impulse is the sum of
// normal impulses across all points of the pair during the step.
struct CollisionEvent {
    EventType type;
    ShapeInfo a, b;
    Vec3 point{}, normal{};
    float impulse = 0;
    // Trigger callbacks need both actors' motion at the overlap, even
    // after a kinematic target stops or another substep begins.
    TriggerMotion motionA{}, motionB{};
};

enum class JointType { fixed, spherical, revolute, prismatic, distance, motion, pulley };
enum class JointMotion { free, locked, limited };

// An optional position/velocity drive and travel stop along a joint axis.
// Spring is force per unit of displacement, damping is force per unit of
// velocity. Angular drives use torques and radians.
struct JointAxis {
    JointMotion motion = JointMotion::free;
    float lower = 0, upper = 0;
    float spring = 0, damping = 0, position = 0, velocity = 0;
    float maxForce = std::numeric_limits<float>::max();
    float restitution = 0, hardness = 1;
    float limitSpring = 0, limitDamping = 0;
};

struct JointOptions {
    JointType type = JointType::fixed;
    BodyId a = noBody, b = noBody; // noBody attaches that frame to the world
    Pose localA, localB;           // local up is the hinge or twist axis
    bool collideConnected = false;
    bool limit = false;
    float lower = 0, upper = 0;    // twist/hinge radians, slide/distance meters
    float cone = -1;               // spherical half-angle in radians, negative disables
    float length = 1;              // distance rest length in meters
    float hertz = 0, damping = 1;  // optional drive toward the reference pose
    float maxForce = 0, maxTorque = 0; // non-positive disables breakage
    float springTarget = 0, motorSpeed = 0, motorForce = 0;
    bool freeSpin = false;
    float coneRestitution = 0, coneHardness = 1;

    // Motion joints use right/forward/up order. Rotation around up is
    // twist. Symmetric limits on multiple translations or both swing
    // axes share a radial or elliptical boundary.
    std::array<JointAxis, 3> linear{}, angular{};
    float gearRatio = 0; // non-zero couples the two twist velocities

    // World-space rope guides. Length counts the second span times ratio.
    Vec3 pulleyA{}, pulleyB{};
    float ratio = 1, stiffness = 1;
    bool rigid = false;
    // Angular positions together form a target rotation vector. Drive
    // along the shortest arc from the current relative orientation.
    bool slerpDrive = false;
};

} // namespace dao::collision
