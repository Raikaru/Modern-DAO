#include "area.h"
#include <Physics/StaticPhysicsStream.h>

#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace dao::collision {
namespace {
namespace wire = Physics::StaticStream;
using wire::Byte;
using wire::Read;
using wire::Word;
using MeshNames = std::unordered_map<std::string_view, size_t>;
constexpr size_t maxSize = 256u << 20;

void require(bool valid, const char *what)
{
    if (!valid) throw std::runtime_error(what);
}

// Only called on records that passed StaticStream::Collection's bounds,
// nesting, string and index checks. Poses are row-major 4 by 4 matrices.
std::string_view stringField(const Byte *&p)
{
    const size_t size = Read(p);
    p += 4;
    if (!size) return {};
    const char *s = reinterpret_cast<const char *>(p);
    require(!std::memchr(s, 0, size), "embedded zero in name");
    p += size + 1;
    return {s, size};
}

float scalar(const Byte *p)
{
    float f;
    std::memcpy(&f, p, sizeof(f));
    require(std::isfinite(f) && std::abs(f) <= 1e6f, "invalid collision coordinate");
    return f;
}

Vec3 point(const Byte *p) { return {scalar(p), scalar(p + 4), scalar(p + 8)}; }

Pose pose(const Byte *p)
{
    auto column = [](const Byte *v) -> Vec3 {
        return {scalar(v), scalar(v + 16), scalar(v + 32)};
    };
    Pose result{column(p), column(p + 4), column(p + 8), column(p + 12)};
    auto dot = [](Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; };
    const Vec3 x = result.right, y = result.forward, z = result.up;
    const Vec3 cross{x.y*y.z - x.z*y.y, x.z*y.x - x.x*y.z, x.x*y.y - x.y*y.x};
    require(std::abs(dot(x,x) - 1) < .01f && std::abs(dot(y,y) - 1) < .01f &&
            std::abs(dot(z,z) - 1) < .01f && std::abs(dot(x,y)) < .01f &&
            std::abs(dot(x,z)) < .01f && std::abs(dot(y,z)) < .01f &&
            dot(cross,z) > .99f, "invalid collision rotation");
    return result;
}

void readMesh(Area &result, MeshNames &names, const Byte *p)
{
    const auto name = stringField(p);
    require(!name.empty() && names.emplace(name, result.meshes.size()).second, "duplicate or missing mesh name");
    stringField(p); // properties
    p += 36 + 16; // descriptor, then SimpleMesh header
    auto &mesh = result.meshes.emplace_back();
    const Word count = Read(p);
    require(count >= 3, "too few triangle mesh points");
    p += 4;
    mesh.points.reserve(count);
    for (Word i = 0; i < count; ++i, p += 12)
        mesh.points.push_back(point(p));
    const Word triangles = Read(p);
    p += 4;
    mesh.indices.resize(3 * triangles);
    std::memcpy(mesh.indices.data(), p, 12 * triangles);
    mesh.flipNormals = (Read(p + 12 * triangles) & 1u) != 0;
}

Shape readShape(const Byte *header, const MeshNames &names)
{
    const Byte *p = header + 16;
    Shape shape;
    switch (Read(header + 4)) {
    case 33:
        shape.kind = Kind::box;
        shape.extents = point(p);
        require(shape.extents.x > 0 && shape.extents.y > 0 && shape.extents.z > 0, "invalid box");
        p += 12;
        break;
    case 35:
        shape.kind = Kind::sphere;
        shape.radius = scalar(p);
        require(shape.radius > 0, "invalid sphere");
        p += 4;
        break;
    case 36:
        shape.kind = Kind::capsule;
        shape.radius = scalar(p);
        shape.height = scalar(p + 4);
        require(shape.radius > 0 && shape.height >= 0, "invalid capsule");
        p += 12;
        break;
    case 39: {
        shape.kind = Kind::mesh;
        const auto it = names.find(stringField(p));
        require(it != names.end(), "unknown mesh reference");
        shape.mesh = it->second;
        p += 8;
        break;
    }
    default: throw std::runtime_error("unknown shape");
    }
    p += 16; // common shape record
    stringField(p);
    stringField(p);
    shape.local = pose(p);
    shape.flags = Read(p + 64);
    shape.group = Read(p + 68) & 0xffffu;
    shape.material = Read(p + 68) >> 16;
    shape.skin = scalar(p + 84);
    shape.mask = Read(p + 104);
    require(shape.group < 32 && !Read(p + 108) && !Read(p + 112) && !Read(p + 116),
            "unsupported collision mask");
    return shape;
}

struct Records {
    const wire::Data &file;
    Word actors = 0, shapes = 0;

    void actor(Actor &a, const Byte *p, const MeshNames &names)
    {
        const Byte *stop = p + Read(p + 8) - 8; // exclude actor trailer
        p += 16;
        stringField(p);
        const auto properties = stringField(p);
        require(!properties.empty(), "missing static metadata");
        const char *fields = properties.data();
        Word id = UINT32_MAX;
        require(wire::Bindings::Index(fields, id), "invalid actor link");
        if (id != UINT32_MAX) {
            require(id == actors && actors < file.actorCount, "invalid actor record index");
            const Byte *r = file.actors + actors++ * wire::ActorStride;
            std::memcpy(&a.objectId, r, 4);
            std::memcpy(&a.roomId, r + 8, 4);
            std::memcpy(&a.soundMaterial, r + 12, 4);
        }
        p += 4; // null body
        stringField(p);
        a.pose = pose(p);
        // The 4x4 pose and density precede the flags and 16-bit group.
        a.actorFlags = Read(p + 68);
        a.actorGroup = Read(p + 72) & 0xffffu;
        p += 78;
        while (p < stop) {
            auto shape = readShape(p, names);
            require(*fields == ',' && wire::Bindings::Index(++fields, id), "invalid shape link");
            shape.hasUserData = id != UINT32_MAX;
            if (shape.hasUserData) {
                require(id == shapes && shapes < file.shapeCount, "invalid shape record index");
                const Byte *r = file.shapes + shapes++ * wire::ShapeStride;
                std::memcpy(&shape.volume, r + 4, 4);
                shape.emitter = r[8] != 0;
                shape.group = 5; // same rebinding as StaticStream::Bindings::Attach
            }
            a.shapes.push_back(shape);
            p += Read(p + 8);
        }
        require(p == stop && *fields == 0, "extra shape data");
    }
};
} // namespace

Area Area::decode(const void *payload, size_t length)
{
    wire::Data data;
    require(length <= maxSize && wire::Parse(payload, length, data), "invalid area envelope");
    std::vector<Byte> bytes;
    wire::RecordIndex index;
    require(wire::Collection(data, 283, bytes, &index), "unsupported static physics collection");
    Area result;
    MeshNames names;
    result.meshes.reserve(index.meshes.size());
    for (size_t off : index.meshes)
        readMesh(result, names, bytes.data() + off + 16);
    result.actors.reserve(index.actors.size());
    Records links{data};
    for (size_t off : index.actors)
        links.actor(result.actors.emplace_back(), bytes.data() + off, names);
    require(links.actors == data.actorCount && links.shapes == data.shapeCount, "unbound area records");
    return result;
}

Area Area::load(const std::string &path)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    const auto end = f.tellg();
    require(end > 0 && end <= std::streamoff(maxSize), "missing or oversized static area");
    std::vector<Byte> bytes(static_cast<size_t>(end));
    f.seekg(0);
    require(bool(f.read(reinterpret_cast<char *>(bytes.data()), end)), "reading static physics data");
    return decode(bytes.data(), bytes.size());
}
} // namespace dao::collision
