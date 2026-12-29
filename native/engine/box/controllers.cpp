#include "PCH/PhysicsPCH.h"
#ifdef DAO_CONTROLLER_RECORD
#include "controller_record.h"
#endif
#include "Physics/PhysicsControllerCapsule.h"
#include "Physics/PhysicsControllerHitReport.h"
#include "Physics/PhysicsScene.h"
#include "Physics/SCtrlBoxDesc.h"
#include "Physics/SCtrlCapsuleDesc.h"
#include "Multithreading/ScopedLock.h"
#include "CCObject.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace Physics {
namespace {
using namespace dao::collision;

constexpr unsigned triggerFlags = 7;
constexpr unsigned controllerGroup = 4;

bool positive(float value) { return value > 0 && std::isfinite(value); }
bool valid(Vec3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

Shape geometry(const ControllerSettings &cfg)
{
    Shape shape;
    shape.kind = cfg.kind;
    shape.group = 0;
    if (cfg.kind == Kind::box) {
        shape.extents = cfg.extents;
    } else {
        shape.radius = cfg.radius;
        shape.height = cfg.height;
        // The body shape is defined along local Y. Character descriptors
        // select a world axis independently of the simulation's gravity.
        if (cfg.upAxis == 2) {
            shape.local.forward = {0, 0, 1};
            shape.local.up = {0, -1, 0};
        } else if (cfg.upAxis == 0) {
            shape.local.right = {0, -1, 0};
            shape.local.forward = {1, 0, 0};
        }
    }
    return shape;
}

Vector3f vector(Vec3 v) { return {v.x, v.y, v.z}; }
} // namespace

IPhysicsController *PhysicsScene::CreateController(SCtrlDesc *desc)
{
    if (!desc) return nullptr;
    Multithreading::ScopedLock lock(&mutex, true);
    auto cfg = ControllerSettings::campaign();
    cfg.skin = desc->skin;
    cfg.step = desc->step;
    cfg.slopeLimit = desc->slope;
    cfg.upAxis = desc->upAxis;
    const Vec3 center{desc->position.x, desc->position.y, desc->position.z};
    if (!valid(center) || cfg.upAxis < 0 || cfg.upAxis > 2 ||
        !(std::isfinite(cfg.skin) && cfg.skin >= 0 && std::isfinite(cfg.step) && cfg.step >= 0 &&
          cfg.slopeLimit >= 0 && cfg.slopeLimit <= 1)) return nullptr;
    switch (desc->GetType()) {
    case 0: {
        const auto &capsule = *static_cast<SCtrlCapsuleDesc *>(desc);
        cfg.radius = capsule.radius;
        cfg.height = capsule.height;
        if (!positive(cfg.radius) || !positive(cfg.height)) return nullptr;
        break;
    }
    case 1: {
        const auto &half = static_cast<SCtrlBoxDesc *>(desc)->extents;
        cfg.kind = Kind::box;
        if (!positive(half.x) || !positive(half.y) || !positive(half.z)) return nullptr;
        cfg.extents = {half.x, half.y, half.z};
        break;
    }
    default:
        return nullptr;
    }
    auto controller = std::make_unique<PhysicsControllerCapsule>(this, cfg, center);
    Register(controller->body, {nullptr, controller.get()});
    controllers.push_back(controller.get());
#ifdef DAO_CONTROLLER_RECORD
    dao::bench::moves::created(this, controller.get(), cfg.upAxis, cfg.slopeLimit, cfg.skin, cfg.step);
#endif
    return controller.release();
}

PhysicsControllerCapsule::PhysicsControllerCapsule(PhysicsScene *owner, const ControllerSettings &cfg, Vec3 center)
    : scene(owner), config(cfg), position(center)
{
    Actor actor;
    actor.pose.position = position;
    actor.shapes.push_back(geometry(config));
    BodyOptions options;
    options.type = BodyType::kinematic;
    body = scene->simulation.createBody(actor, options);
}

PhysicsControllerCapsule::~PhysicsControllerCapsule()
{
#ifdef DAO_CONTROLLER_RECORD
    dao::bench::moves::removed(this);
#endif
    scene->Remove(body);
    auto &all = scene->controllers;
    all.erase(std::remove(all.begin(), all.end(), this), all.end());
}

void PhysicsControllerCapsule::QueueRelease()
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (queued) return;
    scene->QueueControllerRelease(this);
    queued = true;
    collisionEnabled = false;
    flags = 0;
    userData = nullptr;
    handler = nullptr;
    scene->simulation.setEnabled(body, false);
}

void PhysicsControllerCapsule::GetMemoryFootprint(int *size, int *extra)
{
    *size = sizeof(*this);
    *extra = 0;
}

void PhysicsControllerCapsule::SetCollision(bool enabled)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    collisionEnabled = enabled && !queued;
    setActorCollision(collisionEnabled);
}

void PhysicsControllerCapsule::SetCollisionEnabled(bool enabled)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    setActorCollision(enabled);
}

void PhysicsControllerCapsule::setActorCollision(bool enabled)
{
    // The backing actor can stop generating physical contacts while the
    // controller continues to block other movers. Only release removes
    // the body from the spatial index.
    if (queued) return;
    const auto &info = scene->simulation.shapeInfo(body, 0);
    const auto next = enabled ? info.actorFlags & ~actorDisableContact : info.actorFlags | actorDisableContact;
    if (next != info.actorFlags) scene->simulation.setActorFilter(body, info.actorGroup, next);
}

void PhysicsControllerCapsule::SetInteraction(int value)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (value >= 0 && value <= 2) interaction = value;
}

void PhysicsControllerCapsule::SetStepOffset(float step)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (std::isfinite(step) && step >= 0) config.step = step;
#ifdef DAO_CONTROLLER_RECORD
    dao::bench::moves::stepOffset(this, config.step);
#endif
}

bool PhysicsControllerCapsule::SetPosition(const float *p)
{
    if (!p || !valid({p[0], p[1], p[2]})) return false;
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (queued) return false;
    Pose pose;
    pose.position = {p[0], p[1], p[2]};
    scene->simulation.setPose(body, pose);
    position = pose.position;
    return true;
}

Math::Vector4f PhysicsControllerCapsule::GetDebugPosition()
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    return {position.x, position.y, position.z, 0};
}

void PhysicsControllerCapsule::resize(const ControllerSettings &cfg)
{
    scene->simulation.setShapeGeometry(body, 0, geometry(cfg));
    config = cfg;
}

bool PhysicsControllerCapsule::SetRadius(float r)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (queued || config.kind != Kind::capsule || !positive(r)) return false;
    auto cfg = config;
    cfg.radius = r;
    resize(cfg);
    return true;
}

bool PhysicsControllerCapsule::SetHeight(float h)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (queued || config.kind != Kind::capsule || !positive(h)) return false;
    auto cfg = config;
    cfg.height = h;
    resize(cfg);
    return true;
}

bool PhysicsControllerCapsule::SetExtents(const float *v)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (queued || config.kind != Kind::box || !v || !positive(v[0]) || !positive(v[1]) || !positive(v[2]))
        return false;
    auto cfg = config;
    cfg.extents = {v[0], v[1], v[2]};
    resize(cfg);
    return true;
}

void PhysicsControllerCapsule::SetTrigger(bool trigger)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    const auto &info = scene->simulation.shapeInfo(body, 0);
    const auto updated = trigger ? info.flags | triggerFlags : info.flags & ~triggerFlags;
    scene->simulation.setShapeFilter(body, 0, info.group, info.mask, updated);
}

void PhysicsControllerCapsule::SetShapesGroup(int group)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (group < 0 || group >= 32) return;
    const auto &info = scene->simulation.shapeInfo(body, 0);
    scene->simulation.setShapeFilter(body, 0, unsigned(group), info.mask, info.flags);
}

void PhysicsControllerCapsule::SetGroupsMask(unsigned mask)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    const auto &info = scene->simulation.shapeInfo(body, 0);
    scene->simulation.setShapeFilter(body, 0, info.group, mask, info.flags);
}

void PhysicsControllerCapsule::refreshObjectId()
{
    // Only actor group 4 uses a CCObject as its user datum. The creature
    // assigns that pointer before assigning the group.
    const auto &info = scene->simulation.shapeInfo(body, 0);
    const auto id = userData && info.actorGroup == controllerGroup
        ? int32_t(static_cast<CCObject *>(userData)->CGameObject_data.Get()) : -1;
    scene->simulation.setActorMetadata(body, id, info.roomId, info.soundMaterial);
}

void PhysicsControllerCapsule::SetActorUserData(void *value)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    userData = value;
    refreshObjectId();
}

void PhysicsControllerCapsule::SetActorGroup(int group)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (group < 0) return;
    scene->simulation.setActorFilter(body, unsigned(group), scene->simulation.shapeInfo(body, 0).actorFlags);
    refreshObjectId();
}

void PhysicsControllerCapsule::ReportSceneChanged()
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    // No static geometry cache survives a move. Invalidate old contact
    // flags and refresh the owner snapshot after a scene change.
    flags = 0;
    refreshObjectId();
}

void PhysicsControllerCapsule::Move(const Math::Vector4f &delta, unsigned groups, float minimum,
                                    unsigned &collisionFlags, float sharpness, const unsigned *mask)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    collisionFlags = 0;
    const Vec3 requested{delta.x, delta.y, delta.z};
    if (!collisionEnabled || !valid(requested) || !std::isfinite(minimum) || minimum < 0 ||
        !std::isfinite(sharpness)) return;

    config.minDistance = minimum;
    QueryFilter filter;
    filter.ignore = body;
    // Keep both masks together. This predicate runs synchronously inside
    // moveController below and does not escape the call.
    const struct {
        unsigned groups;
        const unsigned *layers;
    } selection{groups, mask};
    filter.accept = [this, &selection](const ShapeInfo &info) {
        // Controller pairs obey the target controller's interaction mode.
        // The scenery layer mask applies only to ordinary shapes.
        auto *other = scene->Owner(info.body).controller;
        const bool active = (selection.groups & (1u << info.group)) != 0;
        if (other) return other->interaction == 0 || (other->interaction == 2 && active);
        return active && !(info.flags & triggerFlags) && (!selection.layers || (*selection.layers & info.mask));
    };

#ifdef DAO_CONTROLLER_RECORD
    dao::bench::moves::Capture capture(this, scene->IsStaticPhysicsLoaded(), delta, groups, minimum,
                                      sharpness, mask);
    if (capture) {
        if (config.kind == Kind::box) capture.box(position, config.extents);
        else capture.capsule(position, config.radius, config.height);
    }
#endif
    const auto move = moveController(scene->simulation, config, position, requested, filter);
    collisionFlags = (move.side ? 1u : 0u) | (move.ceiling ? 2u : 0u) | (move.ground ? 4u : 0u);
#ifdef DAO_CONTROLLER_RECORD
    if (capture) {
        for (const auto &hit : move.hits) {
            if (scene->Owner(hit.info.body).controller) capture.controllerHit();
            else if (hit.info.type != BodyType::fixed) capture.dynamicHit();
        }
        capture.finish(sharpness < 0 ? position : move.center, collisionFlags);
    }
#endif
    if (sharpness < 0) return; // collision test only
    flags = collisionFlags;
    Pose pose;
    pose.position = move.center;
    scene->simulation.setPose(body, pose);
    position = pose.position;
    report(move);
}

void PhysicsControllerCapsule::report(const ControllerMotion &move)
{
    // Dispatch after broadphase traversal. A callback may queue either
    // participant for release, or replace the handler for the next contact.
    for (const auto &hit : move.hits) {
        if (!handler || queued) return;
        if (!scene->simulation.hasBody(hit.info.body)) continue;
        if (auto *other = scene->Owner(hit.info.body).controller) {
            if (!other->queued) {
                ControllersHit controllersHit{this, other, hit.info};
                handler->onControllerHit(&controllersHit);
            }
            continue;
        }
        ControllerShapeHit shapeHit{this, vector(hit.point), vector(hit.normal), vector(hit.direction),
                                    hit.length, hit.info};
        const int action = handler->onShapeHit(&shapeHit);
        if (action != 1 || !scene->simulation.hasBody(hit.info.body)) continue;
        const auto state = scene->simulation.state(hit.info.body);
        if (state.type != BodyType::dynamic) continue;
        // A requested push transfers the blocked motion along the contact
        // normal over a simulation step. Exclude gravity and step probes.
        const auto d = hit.direction;
        const float vertical = config.upAxis == 0 ? d.x : config.upAxis == 1 ? d.y : d.z;
        if (std::abs(vertical) > .999f) continue;
        const auto n = hit.normal;
        const float into = std::max(0.f, -(d.x * n.x + d.y * n.y + d.z * n.z));
        const float blocked = hit.length - std::max(hit.distance - config.skin, 0.f);
        const float speed = into * blocked / dao::port::physics::maxStep;
        const auto v = state.velocity;
        const float impulse = state.mass * std::max(0.f, speed + n.x * v.x + n.y * v.y + n.z * v.z);
        if (impulse > 0)
            scene->simulation.impulse(hit.info.body, {-n.x * impulse, -n.y * impulse, -n.z * impulse}, hit.point);
    }
}

} // namespace Physics
