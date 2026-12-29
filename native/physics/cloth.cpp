#include "cloth.h"

#include <Physics/ClothGeometry.h>
#include <Physics/MeshFootprint.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace dao::collision {
namespace {
static_assert(sizeof(Vec3) == 12);

// Bound the cost of constructing constraints from an untrusted hierarchy.
// The largest cloth in the PC collection has 104 points and 145 triangles.
constexpr unsigned maxPoints = 1u << 16;
constexpr unsigned maxTriangles = 1u << 18;
constexpr float interval = 1.f / 60.f;
constexpr char portableHeader[] = "DAO\001CLTH";

Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float length(Vec3 v) { return std::sqrt(dot(v, v)); }
bool valid(Vec3 v)
{
    return std::abs(v.x) <= 1e6f && std::abs(v.y) <= 1e6f && std::abs(v.z) <= 1e6f;
}
bool unit(float value) { return value >= 0 && value <= 1; }

template <typename T> T load(const void *ptr, size_t index, size_t stride)
{
    T value;
    std::memcpy(&value, static_cast<const unsigned char *>(ptr) + index * stride, sizeof(value));
    return value;
}
template <typename T> void store(void *ptr, size_t index, size_t stride, T value)
{
    std::memcpy(static_cast<unsigned char *>(ptr) + index * stride, &value, sizeof(value));
}
} // namespace

std::vector<unsigned char> Cloth::cook(const ClothSource &mesh)
{
    // The hierarchy XML importer supplies strided points and 16- or 32-bit
    // indices. Mark this stream as geometry only, never as an SDK cook.
    const unsigned n = mesh.numVertices, t = mesh.numTriangles, width = mesh.indexWidth;
    if (!mesh.points || !mesh.indices || mesh.pointStride < 12 || (width != 2 && width != 4) ||
        n < 3 || n > maxPoints || t == 0 || t > maxTriangles ||
        !std::isfinite(mesh.weldingDistance) || mesh.weldingDistance < 0)
        return {};
    std::vector<unsigned char> bytes(32 + 12 * (n + t));
    auto *dst = bytes.data();
    std::memcpy(dst, portableHeader, 8);
    store(dst, 2, 4, 1u);
    store(dst, 3, 4, 1u);
    store(dst, 5, 4, mesh.weldingDistance);
    store(dst, 6, 4, n);
    for (unsigned i = 0; i < n; ++i) {
        const Vec3 point = load<Vec3>(mesh.points, i, mesh.pointStride);
        if (!valid(point)) return {};
        store(dst + 28, i, 12, point);
    }
    store(dst + 28 + n * 12, 0, 4, t);
    for (unsigned i = 0; i < t * 3; ++i) {
        const unsigned index = width == 2 ? load<std::uint16_t>(mesh.indices, i, width)
                                          : load<unsigned>(mesh.indices, i, width);
        if (index >= n) return {};
        store(dst + 32 + n * 12, i, 4, index);
    }
    return bytes;
}

std::optional<Cloth> Cloth::create(const void *bytes, size_t size, const Pose &pose,
                                   const ClothSettings &s)
{
    namespace wire = Physics::LegacyCloth;
    const auto *src = static_cast<const unsigned char *>(bytes);
    const bool portable = src && size >= 12 && !std::memcmp(src, portableHeader, 8) && wire::Word(src + 8) == 1;
    wire::Geometry mesh;
    if ((!portable && !wire::IsVersion3(src, size)) || !wire::ReadGeometry(src, size, mesh) ||
        mesh.vertices > maxPoints || mesh.triangles > maxTriangles ||
        !unit(s.stretch) || !unit(s.bend) || !unit(s.damping) || !valid(s.acceleration) ||
        !(s.density > 0 && s.density <= 1e6f) || !s.iterations || s.iterations > 256 ||
        !std::isfinite(s.wakeTime) || !std::isfinite(s.sleepSpeed))
        return std::nullopt;

    Cloth cloth;
    cloth.settings = s;
    cloth.wake(s.wakeTime);
    cloth.points.reserve(mesh.vertices);
    for (unsigned i = 0; i < mesh.vertices; ++i) {
        const auto local = load<Vec3>(mesh.points, i, 12);
        const Vec3 world = transform(pose, local);
        if (!valid(local) || !valid(world)) return std::nullopt;
        cloth.points.push_back(world);
    }
    cloth.triangles.resize(3 * mesh.triangles);
    std::memcpy(cloth.triangles.data(), mesh.indices, 12 * mesh.triangles);
    cloth.particles.resize(mesh.vertices);
    cloth.surfaceNormals.resize(mesh.vertices);
    cloth.makeLinks();
    if (cloth.stretch.empty()) return std::nullopt;
    cloth.updateNormals();
    return cloth;
}

void Cloth::makeLinks()
{
    // One stretch constraint per undirected edge. Two adjacent triangles
    // also constrain their opposite points, resisting folds across the edge.
    // Preserve index seams in the rendered mesh, even at coincident points.
    std::map<std::pair<unsigned, unsigned>, unsigned> opposite;
    std::vector<float> mass(points.size());
    for (size_t i = 0; i < triangles.size(); i += 3) {
        const unsigned *v = triangles.data() + i;
        const Vec3 e = points[v[1]] - points[v[0]], f = points[v[2]] - points[v[0]];
        const float area = length(cross(e, f)) * .5f;
        if (area <= 1e-12f) continue;
        for (int j = 0; j < 3; ++j) {
            unsigned a = v[j], b = v[(j + 1) % 3], c = v[(j + 2) % 3];
            mass[a] += area * (settings.density / 3);
            if (b < a) std::swap(a, b);
            const auto [it, inserted] = opposite.emplace(std::make_pair(a, b), c);
            if (inserted) {
                stretch.push_back({a, b, length(points[b] - points[a]), 0});
            } else if (settings.bend > 0 && it->second != c) {
                const unsigned d = it->second;
                bend.push_back({c, d, length(points[d] - points[c]), 0});
            }
        }
    }
    for (size_t i = 0; i < points.size(); ++i)
        particles[i].inverseMass = 1.f / std::max(1e-10f, mass[i]);
}

void Cloth::updateNormals()
{
    std::fill(surfaceNormals.begin(), surfaceNormals.end(), Vec3{});
    for (size_t i = 0; i < triangles.size(); i += 3) {
        const auto a = triangles[i], b = triangles[i + 1], c = triangles[i + 2];
        const Vec3 normal = cross(points[b] - points[a], points[c] - points[a]);
        for (auto vertex : {a, b, c})
            surfaceNormals[vertex] = surfaceNormals[vertex] + normal;
    }
    for (auto &n : surfaceNormals) {
        const float len = length(n);
        n = len > 1e-12f ? n * (1 / len) : Vec3{0, 0, 1};
    }
}

Vec3 Cloth::transform(const Pose &pose, Vec3 local)
{
    return pose.position + pose.right * local.x + pose.forward * local.y + pose.up * local.z;
}

Vec3 Cloth::toLocal(const Pose &pose, Vec3 point)
{
    const Vec3 v = point - pose.position;
    return {dot(v, pose.right), dot(v, pose.forward), dot(v, pose.up)};
}

std::optional<Vec3> Cloth::overlap(const Shape &shape, const Pose &pose, Vec3 point, float thickness)
{
    const Vec3 local = toLocal(pose, point);
    if (!valid(local) || !std::isfinite(thickness) || thickness < 0) return std::nullopt;
    Vec3 separation = local;
    // An attachment tests a particle's radius, half the authored cloth
    // thickness. This is independent of the rigid body's contact skin.
    float distance = thickness * .5f;
    switch (shape.kind) {
    case Kind::box:
        if (!valid(shape.extents) || shape.extents.x < 0 || shape.extents.y < 0 || shape.extents.z < 0)
            return std::nullopt;
        separation = {std::max(std::abs(local.x) - shape.extents.x, 0.f),
                      std::max(std::abs(local.y) - shape.extents.y, 0.f),
                      std::max(std::abs(local.z) - shape.extents.z, 0.f)};
        break;
    case Kind::capsule:
        if (!std::isfinite(shape.height) || shape.height < 0) return std::nullopt;
        separation.y -= std::clamp(local.y, -.5f * shape.height, .5f * shape.height);
        [[fallthrough]];
    case Kind::sphere:
        if (!std::isfinite(shape.radius) || shape.radius < 0) return std::nullopt;
        distance += shape.radius;
        break;
    default:
        return std::nullopt;
    }
    if (dot(separation, separation) > distance * distance) return std::nullopt;
    return local;
}

bool Cloth::pin(size_t vertex, Vec3 target)
{
    if (vertex >= points.size() || !valid(target)) return false;
    auto &p = particles[vertex];
    const auto delta = target - p.target;
    if (!p.pinned || dot(delta, delta) > 0) wake(settings.wakeTime);
    p.pinned = true;
    p.target = target;
    return true;
}

void Cloth::release(size_t vertex)
{
    if (vertex >= points.size() || !particles[vertex].pinned) return;
    particles[vertex].pinned = false;
    wake(settings.wakeTime);
}

Vec3 Cloth::reactionImpulse(size_t vertex) const
{
    return vertex < particles.size() && particles[vertex].pinned ? particles[vertex].impulse : Vec3{};
}

void Cloth::setAcceleration(Vec3 value)
{
    if (valid(value)) settings.acceleration = value;
}

void Cloth::sleep()
{
    asleep = true;
    for (auto &p : particles) p.velocity = {};
}

void Cloth::wake(float seconds)
{
    asleep = false;
    awakeTime = std::max(0.f, seconds);
}

void Cloth::setFrozen(bool value)
{
    if (settings.frozen && !value) wake(settings.wakeTime);
    settings.frozen = value;
}

void Cloth::solve(std::vector<Link> &links, float compliance, float inverseStep)
{
    for (auto &link : links) {
        Particle &a = particles[link.a], &b = particles[link.b];
        const float wa = a.pinned ? 0 : a.inverseMass;
        const float wb = b.pinned ? 0 : b.inverseMass;
        if (wa + wb == 0) continue;
        const Vec3 delta = points[link.b] - points[link.a];
        const float len = length(delta);
        if (len < 1e-10f) continue;

        // XPBD compliance is scaled by the step squared. Using the combined
        // inverse mass makes the artist's stiffness a fraction at 60 Hz.
        const float alpha = compliance * (wa + wb);
        const float d = (len - link.length - alpha * link.multiplier) / (wa + wb + alpha);
        link.multiplier += d;
        const Vec3 correction = delta * (d / len);
        if (a.pinned) a.impulse = a.impulse + correction * inverseStep;
        else points[link.a] = points[link.a] + correction * wa;
        if (b.pinned) b.impulse = b.impulse - correction * inverseStep;
        else points[link.b] = points[link.b] - correction * wb;
    }
}

void Cloth::advance(float dt, Vec3 acceleration, float pinFraction)
{
    const float inv = 1.f / dt;
    const float decay = std::pow(1 - settings.damping, dt / interval);
    for (size_t i = 0; i < points.size(); ++i) {
        auto &p = particles[i];
        p.previous = points[i];
        const Vec3 velocity = p.velocity * decay + acceleration * dt;
        if (p.pinned) {
            const Vec3 next = pinFraction == 1 ? p.target : points[i] + (p.target - points[i]) * pinFraction;
            p.impulse = p.impulse + (velocity - (next - points[i]) * inv) * (1.f / p.inverseMass);
            points[i] = next;
        } else {
            points[i] = points[i] + velocity * dt;
        }
    }
    for (auto &l : stretch) l.multiplier = 0;
    for (auto &l : bend) l.multiplier = 0;
    const auto compliance = [inv](float k) {
        return (1 - k) / std::max(k, 1e-8f) * (interval * inv) * (interval * inv);
    };
    const float stretchAlpha = compliance(settings.stretch), bendAlpha = compliance(settings.bend);
    for (unsigned i = 0; i < settings.iterations; ++i) {
        if (settings.stretch > 0) solve(stretch, stretchAlpha, inv);
        solve(bend, bendAlpha, inv);
    }
    float speed2 = 0;
    for (size_t i = 0; i < points.size(); ++i) {
        auto &p = particles[i];
        p.velocity = (points[i] - p.previous) * inv;
        speed2 = std::max(speed2, dot(p.velocity, p.velocity));
    }
    const float threshold = settings.sleepSpeed < 0 ? .01f : settings.sleepSpeed;
    if (speed2 >= threshold * threshold) awakeTime = settings.wakeTime;
    else if ((awakeTime -= dt) <= 0) sleep();
}

bool Cloth::step(float seconds, Vec3 gravity)
{
    for (auto &p : particles) p.impulse = {};
    if (asleep || frozen() || !(seconds >= 1e-7f && seconds <= 1) || !valid(gravity)) return false;
    const Vec3 acceleration = settings.acceleration + (settings.gravity ? gravity : Vec3{});
    const auto count = static_cast<unsigned>(std::ceil(seconds / interval));
    for (unsigned remaining = count; remaining > 0 && !asleep; --remaining)
        advance(seconds / count, acceleration, 1.f / remaining);
    updateNormals();
    return true;
}

ClothBounds Cloth::bounds() const
{
    Vec3 lo = points.front(), hi = lo;
    for (auto v : points) {
        lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
        hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
    }
    return {(lo + hi) * .5f, length(hi - lo) * .5f};
}

bool Cloth::write(Physics::MeshFootprint &out) const
{
    // Position and normal often share an interleaved allocation with UVs.
    // Check the whole view before touching any part of the renderer's mesh.
    const bool parents = out.parentIndicesBegin || out.numParentIndicesPtr;
    if (!out.verticesPosBegin || !out.indicesBegin || !out.numVerticesPtr || !out.numIndicesPtr ||
        out.maxVertices < points.size() || out.maxIndices < triangles.size() ||
        out.verticesPosByteStride < sizeof(Vec3) || out.indicesByteStride < sizeof(unsigned) ||
        (out.verticesNormalBegin && out.verticesNormalByteStride < sizeof(Vec3)) ||
        (parents && (!out.parentIndicesBegin || !out.numParentIndicesPtr ||
                     out.maxParentIndices < points.size() || out.parentIndicesByteStride < sizeof(unsigned))))
        return false;
    for (size_t i = 0; i < points.size(); ++i) {
        store(out.verticesPosBegin, i, out.verticesPosByteStride, points[i]);
        if (out.verticesNormalBegin)
            store(out.verticesNormalBegin, i, out.verticesNormalByteStride, surfaceNormals[i]);
        if (parents) store(out.parentIndicesBegin, i, out.parentIndicesByteStride, static_cast<unsigned>(i));
    }
    for (size_t i = 0; i < triangles.size(); ++i)
        store(out.indicesBegin, i, out.indicesByteStride, triangles[i]);
    *out.numVerticesPtr = static_cast<unsigned>(points.size());
    *out.numIndicesPtr = static_cast<unsigned>(triangles.size());
    if (parents) *out.numParentIndicesPtr = *out.numVerticesPtr;
    return true;
}

size_t Cloth::memoryBytes() const
{
    return (points.capacity() + surfaceNormals.capacity()) * sizeof(Vec3) +
           particles.capacity() * sizeof(Particle) + triangles.capacity() * sizeof(unsigned) +
           (stretch.capacity() + bend.capacity()) * sizeof(Link);
}

} // namespace dao::collision
