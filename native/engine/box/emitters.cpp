#include "PCH/PhysicsPCH.h"
#include "box/access.h"
#include "box/transforms.h"
#include "GeodesicSphere.h"
#include "Math/Vector3.h"
#include "Multithreading/ScopedLock.h"
#include "Physics/PhysicsActor.h"
#include "Physics/PhysicsScene.h"
#include <algorithm>

float RandomUnitFloat();

namespace Physics {
GeodesicSphere *GetGeodesicSphere();
namespace {
using namespace dao::collision;
using namespace dao::campaign;
using Multithreading::ScopedLock;

// This stream is private to physics emitters. Keep its call ordering separate
// from the game RNG and the sampler in GeodesicSphere.
unsigned random15()
{
    static unsigned seed = 0;
    seed = seed * 0x343fd + 0x269ec3;
    return (seed >> 16) & 0x7fff;
}
float signedUnit() { return random15() * (2.0f / 32767.0f) - 1.0f; }
float unit() { return random15() * (1.0f / 32767.0f); }
Vector3f v3(Vec3 v) { return {v.x, v.y, v.z}; }
Vector3f direction() { return *GetGeodesicSphere()->GetRandomVertex(); }

struct EmitterShape {
    const Shape &shape;
    Pose pose;
    EmitterShape(const BodyShape &ref)
        : shape(ref.scene->simulation.actor(ref.body).shapes.at(ref.index)),
          pose(worldPose(ref.scene->simulation.state(ref.body).pose, shape.local)) {}
};
} // namespace

Vector3f *PhysicsActor::GetRandomPointInShape(Vector3f *out, BodyShape *ref)
{
    ScopedLock lock(&scene->mutex, true);
    *out = Vector3f::Zero();
    if (!ref || !scene->simulation.hasBody(ref->body)) return out;
    const auto [s, p] = EmitterShape(*ref);
    const auto center = v3(p.position);
    if (s.kind == Kind::box) {
        const float z = signedUnit(), y = signedUnit(), x = signedUnit();
        *out = center + Vector3f(x * s.extents.x, y * s.extents.y, z * s.extents.z);
    } else if (s.kind == Kind::capsule) {
        const float t = RandomUnitFloat();
        const float radius = RandomUnitFloat() * s.radius;
        *out = center + v3(p.forward) * (s.height * (.5f - t)) + direction() * radius;
    } else if (s.kind == Kind::sphere) {
        const float radius = RandomUnitFloat() * s.radius;
        *out = center + direction() * radius;
    }
    return out;
}

void PhysicsActor::GetRandomPointAndNormalInShape(BodyShape *ref, Vector3f *point, Vector3f *normal)
{
    ScopedLock lock(&scene->mutex, true);
    *point = Vector3f::Zero();
    *normal = Vector3f::UnitZ();
    if (!ref || !scene->simulation.hasBody(ref->body)) return;
    const auto [s, p] = EmitterShape(*ref);
    const auto center = v3(p.position);
    if (s.kind == Kind::box) {
        const unsigned side = random15() % 6;
        const float u = signedUnit(), v = signedUnit();
        const float sign = side % 2 ? 1.f : -1.f;
        const unsigned axis = side / 2;
        const auto ext = s.extents;
        *point = center + Vector3f(ext.x * (axis == 0 ? sign : u),
                                   ext.y * (axis == 1 ? sign : axis == 0 ? u : v),
                                   ext.z * (axis == 2 ? sign : v));
        *normal = v3(axis == 0 ? p.right : axis == 1 ? p.forward : p.up) * sign;
    } else if (s.kind == Kind::sphere) {
        *normal = direction();
        *point = center + *normal * s.radius;
    } else if (s.kind == Kind::capsule) {
        const auto axis = v3(p.forward);
        const float t = unit(), radius = unit() * s.radius;
        const auto offset = axis * (s.height * (.5f - t)) + direction() * radius;
        const auto distance = dot(p.forward, vector(&offset.x));
        const auto nearest = axis * std::clamp(distance, -s.height * .5f, s.height * .5f);
        *normal = Vector3::Normalized(offset - nearest);
        *point = center + nearest + *normal * s.radius;
    }
}

Vector3f *PhysicsActor::GetRandomPointInside(Vector3f *out)
{
    ScopedLock lock(&scene->mutex, true);
    if (shapeData.empty()) return GetRandomPointInShape(out, nullptr);
    // Static compounds were originally split into one actor per child.
    const auto actorIndex = random15(), shapeIndex = random15();
    return GetRandomPointInShape(out, &shapeData[(IsStatic() ? actorIndex : shapeIndex) % shapeData.size()]);
}
} // namespace Physics
