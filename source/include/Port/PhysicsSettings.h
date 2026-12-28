#pragma once

#include <cstdint>

namespace dao { namespace port { namespace physics {

// PhysicsWorld::CreateScene, PhysicsManager::Initialize and PhysicsScene.
// The SDK's collision skin and the creature's clearance are distinct.
constexpr float gravity = -9.8f;
constexpr float maxStep = 1.0f / 30.0f;
constexpr int maxIterations = 1;
constexpr float collisionSkin = 0.05f;
constexpr float friction = 0.5f;
constexpr float restitution = 0.5f;

constexpr std::uint32_t groupBit(unsigned group) { return std::uint32_t(1) << group; }
constexpr std::uint32_t contacts(unsigned group)
{
    return group == 1 || group == 6 ? groupBit(5) :
           group == 5 ? groupBit(1) | groupBit(6) :
           group == 3 || group == 8 ? groupBit(4) :
           group == 4 ? groupBit(3) | groupBit(8) : 0u;
}

// CCCreature::CreatePhysicsController and UpdateController. The downward
// displacement is sent to move() once per update, without multiplying by dt.
constexpr float partyMinHeight = 1.426f;
constexpr float partyMinRadius = 0.35f;
constexpr float controllerSkin = 0.1f;
constexpr float stepOffset = 0.5f;
constexpr double slopeAngle = 1.0471967458724976;
constexpr float minMove = 0.001f;
constexpr float downMove = -9.81f;
constexpr std::uint32_t movementMask = 0x02011134u;

struct Capsule {
    float radius;
    float height; // between hemisphere centers
    float centerAboveFeet;
};

inline Capsule creatureCapsule(float height, float radius, bool partyMember)
{
    if (partyMember) {
        if (height < partyMinHeight) height = partyMinHeight;
        if (radius < partyMinRadius) radius = partyMinRadius;
    }
    const float body = radius * 0.6f;
    const float r = body < 0.1f ? 0.1f : body;
    const double available = height - body * 2.0 - 0.20000000298023224;
    const double lower = r + 0.1f;
    const float cylinder = float(available < lower ? lower : available);
    return {r, cylinder, float(cylinder * 0.5 + body + controllerSkin)};
}

}}} // namespace dao::port::physics
