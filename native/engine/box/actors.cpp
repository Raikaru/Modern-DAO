#include "PCH/PhysicsPCH.h"
#include "box/access.h"
#include "box/transforms.h"
#include "Multithreading/ScopedLock.h"
#include "Physics/ISimulatable.h"
#include "Physics/ISimulatableNode.h"
#include "Physics/Joint.h"
#include "Physics/PhysicsObject.h"
#include "Physics/PhysicsParticleActor.h"
#include "Physics/PhysicsScene.h"
#include "Quaternion.h"
#include <algorithm>

namespace Physics {
using namespace dao::collision;
using namespace dao::campaign;
using Multithreading::ScopedLock;

PhysicsActor::PhysicsActor(PhysicsObject *parent, PhysicsScene *owner) : object(parent), scene(owner), shapes(0)
{
    ScopedLock lock(&scene->mutex, true);
    scene->actors.push_back(this);
}

PhysicsActor::~PhysicsActor()
{
    ScopedLock lock(&scene->mutex, true);
    for (auto *j : joints) delete j;
    joints.clear();
    scene->Remove(body);
    auto &all = scene->actors;
    all.erase(std::remove(all.begin(), all.end(), this), all.end());
}

PhysicsParticleActor::~PhysicsParticleActor() = default;

void PhysicsActor::ReleaseOwner()
{
    if (node) node->ClearPhysicsActor();
    node = nullptr;
}

void PhysicsActor::RemoveFromScene()
{
    if (object) object->RemoveActor(this);
    object = nullptr;
    // A queued actor must disappear from queries before the next step.
    if (scene->simulation.hasBody(body)) scene->simulation.setEnabled(body, false);
}

ISimulatable *PhysicsActor::GetOwnerSimulatable()
{
    return !forceStatic && node ? node->GetOwnerSimulatable() : nullptr;
}

int PhysicsActor::Slot32() { return -1; }

void PhysicsActor::GetMemoryFootprint(int *size, int *extra)
{
    *size = static_cast<int>(sizeof(*this) + name.size() * sizeof(wchar_t));
    *extra = static_cast<int>(shapeData.capacity() * sizeof(BodyShape) + shapes.size() * sizeof(ShapeRef) +
                             joints.capacity() * sizeof(Joint *) + jointPrototypes.capacity() * sizeof(JointPrototype *));
}

void PhysicsActor::CreateLinkedObjects()
{
    ScopedLock lock(&scene->mutex, true);
    for (auto *prototype : linkedObjectPrototypes) {
        auto *other = object ? object->FindActorBySimulatableNodeName(&prototype->name) : nullptr;
        prototype->Create(this, other);
    }
    linkedObjectPrototypes.clear();
}

void PhysicsActor::DisableCollisionWith(PhysicsActor &other)
{
    if (scene != other.scene || this == &other) return;
    ScopedLock lock(&scene->mutex, true);
    auto &sim = scene->simulation;
    if (sim.hasBody(body) && sim.hasBody(other.body)) sim.setPairCollision(body, other.body, false);
}

Math::Matrix4x4f PhysicsActor::GetGlobalPose()
{
    ScopedLock lock(&scene->mutex, true);
    if (!scene->simulation.hasBody(body)) return *Math::Matrix4x4f::GetIdentity();
    return toMatrix(scene->simulation.state(body).pose);
}

void PhysicsActor::SetGlobalPose(const float *m)
{
    ScopedLock lock(&scene->mutex, true);
    auto &sim = scene->simulation;
    if (!sim.hasBody(body)) return;
    const auto pose = toPose(m);
    if (IsKinematic() && scene->IsSimulationEnabled()) sim.setKinematicTarget(body, pose);
    else sim.setPose(body, pose);
}

void PhysicsActor::SetGlobalPosition(float *position)
{
    ScopedLock lock(&scene->mutex, true);
    auto &sim = scene->simulation;
    if (!sim.hasBody(body)) return;
    auto pose = sim.state(body).pose;
    pose.position = vector(position);
    sim.setPose(body, pose);
}

void PhysicsActor::SetGlobalOrientation(Quaternion *rotation)
{
    ScopedLock lock(&scene->mutex, true);
    auto &sim = scene->simulation;
    if (!sim.hasBody(body)) return;
    Math::Matrix4x4f m;
    Math::Matrix4x4f::FromQuaternion(&m, Math::VectorUA4f(&rotation->x));
    auto pose = toPose(m.m);
    pose.position = sim.state(body).position;
    sim.setPose(body, pose);
}

void PhysicsActor::SetKinematic(bool on)
{
    ScopedLock lock(&scene->mutex, true);
    if (IsStatic() || IsKinematic() == on || !scene->simulation.hasBody(body)) return;
    scene->simulation.setBodyType(body, on ? BodyType::kinematic : BodyType::dynamic);
    bodyType = on ? 1 : 0;
}

void PhysicsActor::SetRoomId(int room)
{
    ScopedLock lock(&scene->mutex, true);
    auto &sim = scene->simulation;
    if (!sim.hasBody(body)) return;
    auto &actor = sim.actor(body);
    sim.setActorMetadata(body, actor.objectId, room, actor.soundMaterial);
}

void PhysicsActor::ConfigureSelection(unsigned id, unsigned mask)
{
    ScopedLock lock(&scene->mutex, true);
    auto &sim = scene->simulation;
    if (!sim.hasBody(body)) return;
    auto &actor = sim.actor(body);
    sim.setActorMetadata(body, id, actor.roomId, actor.soundMaterial);
    SetGroupsMask(mask);
    if (auto *owner = GetOwnerSimulatable()) owner->GetAnimatable();
}

namespace {
void changeMask(PhysicsActor &actor, unsigned keep, unsigned set)
{
    ScopedLock lock(&actor.scene->mutex, true);
    auto &sim = actor.scene->simulation;
    if (!sim.hasBody(actor.body)) return;
    const auto &parts = sim.actor(actor.body).shapes;
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto &s = parts[i];
        const auto updated = (s.mask & keep) | set;
        if (s.mask != updated) sim.setShapeFilter(actor.body, i, s.group, updated, s.flags);
    }
}
} // namespace

void PhysicsActor::SetGroupsMask(unsigned mask) { changeMask(*this, 0, mask); }
void PhysicsActor::SetGroupsMaskBits(unsigned mask, bool enabled)
{
    changeMask(*this, ~mask, enabled ? mask : 0);
}

bool PhysicsActor::HasGroupsMaskBits(unsigned mask) { return (GetGroupsMask() & mask) != 0; }

unsigned PhysicsActor::GetGroupsMask()
{
    ScopedLock lock(&scene->mutex, true);
    unsigned result = 0;
    if (scene->simulation.hasBody(body))
        for (const auto &part : scene->simulation.actor(body).shapes) result |= part.mask;
    return result;
}

ECBase::ECString &ShapeRef::GetShapeName(ECBase::ECString *out)
{
    if (ptr) *out = ptr->name;
    else out->Assign(L"");
    return *out;
}

float ShapeRef::Volume() const { return shapeOf(*this).volume; }
bool ShapeRef::AllowsEmitterSpawn() const { return shapeOf(*this).emitter; }

ShapeRef PhysicsActor::FindShapeByName(ECBase::ECString *wanted)
{
    if (wanted && wanted->size())
        for (auto &shape : shapeData)
            if (shape.name == *wanted) return {&shape};
    return {};
}

void PhysicsActor::apply(const float *value, const float *position, int mode, bool localForce, bool localPoint,
                         bool angular)
{
    ScopedLock lock(&scene->mutex, true);
    auto &sim = scene->simulation;
    if (!IsDynamic() || !sim.hasBody(body)) return;
    const auto state = sim.state(body);
    auto v = vector(value);
    if (localForce) v = rotate(state.pose, v);
    std::optional<Vec3> at;
    if (position) {
        at = vector(position);
        if (localPoint) at = add(state.position, rotate(state.pose, *at));
    }
    // The campaign takes at most one fixed step per update. The two smooth
    // impulse modes therefore apply once, just like their ordinary versions.
    enum Mode { force, impulse, change, smoothImpulse, smoothChange, acceleration };
    const bool instant = mode == impulse || mode == smoothImpulse || mode == change || mode == smoothChange;
    const bool independent = mode == change || mode == smoothChange || mode == acceleration;
    if (angular) {
        if (independent && instant) sim.setVelocity(body, state.velocity, add(state.angularVelocity, v));
        else if (instant) sim.angularImpulse(body, v);
        else sim.torque(body, independent ? scale(v, state.mass) : v);
    } else {
        if (independent) v = scale(v, state.mass);
        if (instant) sim.impulse(body, v, at);
        else sim.force(body, v, at);
    }
}

void PhysicsActor::AddForceAtPos(const float *v, const float *p, int mode)
{
    apply(v, p, mode, false, false, false);
}
void PhysicsActor::AddForceAtLocalPos(const float *v, const float *p, int mode)
{
    apply(v, p, mode, false, true, false);
}
void PhysicsActor::AddLocalForceAtPos(const float *v, const float *p, int mode)
{
    apply(v, p, mode, true, false, false);
}
void PhysicsActor::AddLocalForceAtLocalPos(const float *v, const float *p, int mode)
{
    apply(v, p, mode, true, true, false);
}
void PhysicsActor::AddForce(const float *v, int mode) { apply(v, nullptr, mode, false, false, false); }
void PhysicsActor::AddLocalForce(const float *v, int mode) { apply(v, nullptr, mode, true, false, false); }
void PhysicsActor::AddTorque(const float *v, int mode) { apply(v, nullptr, mode, false, false, true); }
void PhysicsActor::AddLocalTorque(const float *v, int mode) { apply(v, nullptr, mode, true, false, true); }
} // namespace Physics
