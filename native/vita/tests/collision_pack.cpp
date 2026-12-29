#include "../area/collision_pack.h"
#include "../area/physics.h"

#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {
using namespace dao::collision;
using namespace dao::vita;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

template<class F> void rejects(F action)
{
    try { action(); }
    catch (const std::runtime_error &) { return; }
    throw std::runtime_error("Invalid collision input accepted");
}

// Compare each real member, never compiler padding or vector storage.
bool same(float a, float b) { return std::memcmp(&a, &b, sizeof(a)) == 0; }
bool same(Vec3 a, Vec3 b) { return same(a.x,b.x) && same(a.y,b.y) && same(a.z,b.z); }

bool same(const Pose &a, const Pose &b)
{
    return same(a.right,b.right) && same(a.forward,b.forward) && same(a.up,b.up) && same(a.position,b.position);
}

void compare(const Area &a, const Area &b)
{
    check(a.meshes.size() == b.meshes.size() && a.actors.size() == b.actors.size(), "Area counts");
    for (std::size_t i = 0; i < a.meshes.size(); ++i) {
        const auto &x = a.meshes[i], &y = b.meshes[i];
        check(x.flipNormals == y.flipNormals && x.indices == y.indices && x.points.size() == y.points.size(),
              "Mesh layout");
        for (std::size_t j = 0; j < x.points.size(); ++j) check(same(x.points[j], y.points[j]), "Vertex bits");
    }
    for (std::size_t i = 0; i < a.actors.size(); ++i) {
        const auto &x = a.actors[i], &y = b.actors[i];
        check(same(x.pose,y.pose) && x.objectId == y.objectId && x.roomId == y.roomId &&
              x.soundMaterial == y.soundMaterial && x.actorFlags == y.actorFlags &&
              x.actorGroup == y.actorGroup && x.shapes.size() == y.shapes.size(), "Actor metadata");
        for (std::size_t j = 0; j < x.shapes.size(); ++j) {
            const auto &s = x.shapes[j], &t = y.shapes[j];
            check(s.kind == t.kind && same(s.local,t.local) && same(s.extents,t.extents) &&
                  same(s.radius,t.radius) && same(s.height,t.height) && s.mesh == t.mesh, "Shape geometry");
            check(s.flags == t.flags && s.group == t.group && s.mask == t.mask && s.material == t.material &&
                  same(s.skin,t.skin) && same(s.volume,t.volume) && s.emitter == t.emitter &&
                  s.hasUserData == t.hasUserData && bool(s.surface) == bool(t.surface), "Shape metadata");
            if (s.surface) {
                check(same(s.surface->friction, t.surface->friction) &&
                      same(s.surface->restitution, t.surface->restitution) &&
                      s.surface->frictionMode == t.surface->frictionMode &&
                      s.surface->restitutionMode == t.surface->restitutionMode, "Surface material");
            }
        }
    }
}

Bytes roundTrip(const Area &area)
{
    auto packed = packCollision(area);
    check(isPackedCollision(packed.data(), packed.size()), "Missing DCPK signature");
    const auto decoded = unpackCollision(packed.data(), packed.size());
    compare(area, decoded);
    check(packed == packCollision(decoded), "Non-repeatable encoding");
    return packed;
}

Area meshArea(unsigned points)
{
    Area area;
    auto &mesh = area.meshes.emplace_back();
    mesh.flipNormals = true;
    mesh.points.resize(points);
    mesh.points[0].x = -0.f;
    mesh.points[1].y = 1;
    mesh.points.back().x = 1;
    mesh.indices = {0, 1, std::int32_t(points-1)};
    return area;
}

void geometry()
{
    for (const unsigned count : {256u,257u,65536u,65537u}) {
        const unsigned width = count <= 256 ? 1 : count <= 65536 ? 2 : 4;
        check(roundTrip(meshArea(count)).size() == 28 + 9 + 12*count + 3*width, "Index width");
    }
    auto area = meshArea(3);
    auto &actor = area.actors.emplace_back();
    actor.objectId = INT32_MIN;
    actor.roomId = INT32_MAX;
    actor.soundMaterial = -31;
    actor.actorGroup = 31;
    actor.actorFlags = 0xf8002200u;
    actor.pose = {{0,1,0},{-1,0,-0.f},{0,0,1},{1,-3.5f,4}};
    auto &shape = actor.shapes.emplace_back();
    shape.kind = Kind::mesh;
    shape.group = 29;
    shape.mask = 0x82100020;
    shape.flags = 0x120008;
    shape.material = 301;
    shape.volume = .735f;
    shape.skin = .01f;
    shape.hasUserData = false;
    shape.emitter = true;
    shape.surface = SurfaceMaterial{.8f, .2f, CombineMode::maximum, CombineMode::minimum};
    shape.local = actor.pose;
    auto &ball = actor.shapes.emplace_back();
    ball.kind = Kind::sphere;
    ball.radius = .31f;
    auto &tube = actor.shapes.emplace_back();
    tube.kind = Kind::capsule;
    tube.radius = .2f;
    tube.height = -0.f;
    auto &floor = area.actors.emplace_back().shapes.emplace_back();
    floor.extents = {4,4,.5f};
    floor.mask = 0x20;
    floor.local.position = {0,0,-.5f};
    const auto packed = roundTrip(area);
    Physics physics(packed.data(), packed.size());
    check(physics.actorCount() == 2 && physics.shapeCount() == 4 && physics.spawn({0,0,0}), "Packed physics");
    check(physics.move(.1f,0).accepted, "Controller movement on packed floor");
}

void put(Bytes &data, std::size_t offset, std::uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i) data.at(offset+i) = std::uint8_t(value >> (i*8));
}

// Recompute independently so malformed records test more than the checksum.
void malformed(Bytes data)
{
    unsigned a = 1, b = 0;
    for (std::size_t i = 28; i < data.size(); ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    put(data, 24, (b << 16) | a);
    rejects([&] { unpackCollision(data.data(), data.size()); });
}

void invalid()
{
    auto area = meshArea(3);
    auto &shape = area.actors.emplace_back().shapes.emplace_back();
    shape.kind = Kind::mesh;
    const auto bytes = packCollision(area);
    check(bytes.size() == 131, "Expected identity poses");
    rejects([] { unpackCollision(nullptr, 0); });
    for (std::size_t length = 0; length < bytes.size(); ++length)
        rejects([&] { unpackCollision(bytes.data(), length); });
    auto bad = bytes;
    bad[0] ^= 1;
    check(!isPackedCollision(bad.data(), bad.size()), "Unknown signature");
    rejects([&] { unpackCollision(bad.data(), bad.size()); });
    bad = bytes;
    ++bad[4];
    check(isPackedCollision(bad.data(), bad.size()), "Version dispatch");
    rejects([&] { Physics unsupported(bad.data(), bad.size()); });
    bad = bytes;
    bad.back() ^= 1;
    rejects([&] { unpackCollision(bad.data(), bad.size()); });
    bad = bytes;
    bad.push_back(0);
    put(bad, 8, std::uint32_t(bad.size()));
    malformed(bad);

    // Header counts, point and triangle budgets, bad floats, actor shape
    // count, skin, volume and mesh reference in a checksum-valid file.
    for (unsigned offset : {12u,16u,20u,28u,32u,37u,76u,117u,121u,127u}) {
        bad = bytes;
        put(bad, offset, UINT32_MAX);
        malformed(bad);
    }
    // Mesh flags, local index, pose bits, shape kind, options and group.
    for (unsigned offset : {36u,73u,101u,102u,103u,104u,126u}) {
        bad = bytes;
        bad[offset] = 0xff;
        malformed(bad);
    }
    bad = bytes;
    bad.pop_back();
    put(bad, 8, std::uint32_t(bad.size()));
    malformed(bad);

    shape.mesh = 1;
    rejects([&] { packCollision(area); });
    shape.mesh = 0;
    shape.local.right.x = -1;
    rejects([&] { packCollision(area); });
    shape.local = {};
    shape.skin = std::numeric_limits<float>::infinity();
    rejects([&] { packCollision(area); });
    shape.skin = -1;
    area.meshes[0].indices.back() = -1;
    rejects([&] { packCollision(area); });
}
} // namespace

int main(int argc, char **argv)
{
    try {
        geometry();
        invalid();
        for (int i = 1; i < argc; ++i) {
            const auto area = Area::load(argv[i]);
            const auto data = roundTrip(area);
            std::printf("%s packed_bytes=%zu\n", argv[i], data.size());
        }
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Collision pack failed: %s\n", e.what());
        return 1;
    }
}
