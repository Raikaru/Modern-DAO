#include "collision_pack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace dao::vita {
namespace {
using namespace collision;
using Byte = std::uint8_t;
using Word = std::uint32_t;
static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);

// Little-endian DCPK v1. No native structures, alignment or pointers are
// written. The header is magic, version, file bytes, mesh/actor/shape counts
// and Adler-32 of the records. Meshes precede actors and their child shapes.
constexpr Byte magic[] = {'D', 'C', 'P', 'K'};
constexpr Word version = 1, headerBytes = 28;
constexpr Word maxBytes = 16u << 20;
constexpr Word maxMeshes = 8192, maxActors = 32768, maxShapes = 65536;
constexpr Word maxPoints = 1u << 20, maxIndices = 3u << 20;

void require(bool ok, const char *reason)
{
    if (!ok) throw std::runtime_error(reason);
}

Word bits(float value)
{
    Word word;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

Word checksum(const Byte *data, std::size_t size)
{
    Word a = 1, b = 0;
    while (size) {
        // At most 5552 input bytes between reductions keeps both sums in u32.
        const Word block = Word(std::min<std::size_t>(size, 5552));
        // Each input affects every following prefix sum in this block.
        // Weighting those terms lets the compiler reduce independent lanes.
        b += block * a;
        for (Word i = 0; i < block; ++i) {
            a += data[i];
            b += (block - i) * data[i];
        }
        data += block;
        a %= 65521;
        b %= 65521;
        size -= block;
    }
    return (b << 16) | a;
}

bool coordinate(float value) { return std::isfinite(value) && std::abs(value) <= 1.e6f; }

void validate(Vec3 p)
{
    require(coordinate(p.x) && coordinate(p.y) && coordinate(p.z), "Invalid collision vector");
}

void validate(const Pose &pose)
{
    const auto x = pose.right, y = pose.forward, z = pose.up;
    validate(x);
    validate(y);
    validate(z);
    validate(pose.position);
    const auto dot = [](Vec3 a, Vec3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; };
    const Vec3 cross{x.y*y.z - x.z*y.y, x.z*y.x - x.x*y.z, x.x*y.y - x.y*y.x};
    require(std::abs(dot(x,x)-1) < .01f && std::abs(dot(y,y)-1) < .01f && std::abs(dot(z,z)-1) < .01f &&
            std::abs(dot(x,y)) < .01f && std::abs(dot(x,z)) < .01f && std::abs(dot(y,z)) < .01f &&
            dot(cross,z) > .99f, "Invalid collision rotation");
}

void validate(const Shape &s, std::size_t meshes)
{
    require(s.group < 32 && coordinate(s.skin) && std::isfinite(s.volume), "Invalid collision shape metadata");
    if (s.surface) {
        const auto &m = *s.surface;
        require(std::isfinite(m.friction) && m.friction >= 0 && m.restitution >= 0 && m.restitution <= 1 &&
                m.frictionMode <= CombineMode::maximum && m.restitutionMode <= CombineMode::maximum,
                "Invalid collision surface");
    }
    if (s.kind == Kind::box) {
        validate(s.extents);
        require(s.extents.x > 0 && s.extents.y > 0 && s.extents.z > 0, "Invalid collision box");
    } else if (s.kind == Kind::sphere || s.kind == Kind::capsule) {
        require(coordinate(s.radius) && s.radius > 0, "Invalid collision radius");
        if (s.kind == Kind::capsule) require(coordinate(s.height) && s.height >= 0, "Invalid capsule height");
    } else {
        // Static Area has no separate live convex-hull table.
        require(s.kind == Kind::mesh && s.mesh < meshes, "Invalid collision mesh reference");
    }
    // Never silently discard data in a field outside the selected primitive.
    require((s.kind == Kind::box || !(bits(s.extents.x) | bits(s.extents.y) | bits(s.extents.z))) &&
            (s.kind == Kind::sphere || s.kind == Kind::capsule || !bits(s.radius)) &&
            (s.kind == Kind::capsule || !bits(s.height)) && (s.kind == Kind::mesh || !s.mesh),
            "Unexpected collision geometry fields");
}

struct MeshBudget {
    std::size_t points = maxPoints, indices = maxIndices;

    void consume(std::size_t vertices, std::size_t count)
    {
        require(vertices >= 3 && vertices <= points && count && count % 3 == 0 && count <= indices,
                "Invalid collision mesh size");
        points -= vertices;
        indices -= count;
    }
};

unsigned indexWidth(std::size_t points) { return points <= 256 ? 1 : points <= 65536 ? 2 : 4; }

// An identity transform costs two bytes. A bit identifies each scalar that
// differs from the default, including negative zero. No quaternion fitting.
constexpr std::array<float, 12> identity{1,0,0, 0,1,0, 0,0,1, 0,0,0};

struct Writer {
    std::vector<Byte> out;

    void word(Word value, unsigned width = 4)
    {
        require(out.size() <= maxBytes - width, "Collision pack too large");
        for (unsigned i = 0; i < width; ++i) out.push_back(Byte(value >> (8*i)));
    }

    void scalar(float v) { word(bits(v)); }
    void vector(Vec3 v) { scalar(v.x); scalar(v.y); scalar(v.z); }

    void pose(const Pose &p)
    {
        validate(p);
        const float values[] = {p.right.x, p.right.y, p.right.z, p.forward.x, p.forward.y, p.forward.z,
                                p.up.x, p.up.y, p.up.z, p.position.x, p.position.y, p.position.z};
        Word fields = 0;
        for (unsigned i = 0; i < identity.size(); ++i)
            if (bits(values[i]) != bits(identity[i])) fields |= 1u << i;
        word(fields, 2);
        for (unsigned i = 0; i < identity.size(); ++i)
            if (fields & (1u << i)) scalar(values[i]);
    }

    void shape(const Shape &s, std::size_t meshes)
    {
        validate(s, meshes);
        word(Word(s.kind), 1);
        word(Word(s.emitter) | (Word(s.hasUserData) << 1) | (Word(s.surface.has_value()) << 2), 1);
        word(s.group, 1);
        word(s.flags);
        word(s.mask);
        word(s.material);
        scalar(s.skin);
        scalar(s.volume);
        pose(s.local);
        if (s.surface) {
            scalar(s.surface->friction);
            scalar(s.surface->restitution);
            word(Word(s.surface->frictionMode), 1);
            word(Word(s.surface->restitutionMode), 1);
        }
        switch (s.kind) {
        case Kind::box: vector(s.extents); break;
        case Kind::sphere: scalar(s.radius); break;
        case Kind::capsule: scalar(s.radius); scalar(s.height); break;
        case Kind::mesh: word(Word(s.mesh)); break;
        default: throw std::runtime_error("Unsupported static collision shape");
        }
    }
};

struct Reader {
    const Byte *data;
    std::size_t remaining;

    const Byte *take(std::size_t size)
    {
        require(remaining >= size, "Truncated collision record");
        const auto *start = data;
        data += size;
        remaining -= size;
        return start;
    }

    Word word(unsigned width = 4)
    {
        const auto *start = take(width);
        Word result = 0;
        for (unsigned i = 0; i < width; ++i) result |= Word(start[i]) << (8*i);
        return result;
    }

    std::int32_t id()
    {
        const Word v = word();
        return v <= INT32_MAX ? std::int32_t(v) : -1 - std::int32_t(~v);
    }

    float scalar()
    {
        const auto raw = word();
        float result;
        std::memcpy(&result, &raw, sizeof(result));
        return result;
    }

    Vec3 vector() { return {scalar(), scalar(), scalar()}; }

    void geometry(Mesh &mesh, Word points, Word indices)
    {
        const unsigned width = indexWidth(points);
        require(12*points + indices*width <= remaining, "Truncated collision mesh");
        mesh.points.resize(points);
        const Word one = 1;
        if (sizeof(Vec3) == 12 && *reinterpret_cast<const unsigned char *>(&one) == 1) {
            // Little-endian targets can copy the complete vertex stream.
            std::memcpy(mesh.points.data(), take(12*points), 12*points);
        } else {
            for (auto &point : mesh.points) point = vector();
        }
        for (const auto point : mesh.points) validate(point);

        mesh.indices.resize(indices);
        const auto *p = take(indices*width);
        if (width == 1) {
            for (auto &index : mesh.indices) index = *p++;
        } else if (width == 2) {
            for (auto &index : mesh.indices) {
                index = p[0] | (p[1] << 8);
                p += 2;
            }
        } else {
            for (auto &index : mesh.indices) {
                const Word value = p[0] | (Word(p[1]) << 8) | (Word(p[2]) << 16) | (Word(p[3]) << 24);
                require(value < points, "Invalid collision index");
                index = std::int32_t(value);
                p += 4;
            }
            return;
        }
        for (const auto index : mesh.indices) require(Word(index) < points, "Invalid collision index");
    }

    Pose pose()
    {
        const Word fields = word(2);
        require(fields < (1u << identity.size()), "Unknown transform fields");
        auto v = identity;
        for (unsigned i = 0; i < v.size(); ++i)
            if (fields & (1u << i)) v[i] = scalar();
        const Pose p{{v[0],v[1],v[2]}, {v[3],v[4],v[5]}, {v[6],v[7],v[8]}, {v[9],v[10],v[11]}};
        validate(p);
        return p;
    }

    void shape(Shape &s, std::size_t meshes)
    {
        s.kind = Kind(word(1));
        const Word options = word(1);
        require(options <= 7, "Unknown shape options");
        s.emitter = (options & 1) != 0;
        s.hasUserData = (options & 2) != 0;
        s.group = word(1);
        s.flags = word();
        s.mask = word();
        s.material = word();
        s.skin = scalar();
        s.volume = scalar();
        s.local = pose();
        if (options & 4) {
            auto &m = s.surface.emplace();
            m.friction = scalar();
            m.restitution = scalar();
            m.frictionMode = CombineMode(word(1));
            m.restitutionMode = CombineMode(word(1));
        }
        switch (s.kind) {
        case Kind::box: s.extents = vector(); break;
        case Kind::sphere: s.radius = scalar(); break;
        case Kind::capsule: s.radius = scalar(); s.height = scalar(); break;
        case Kind::mesh: s.mesh = word(); break;
        default: throw std::runtime_error("Unsupported static collision shape");
        }
        validate(s, meshes);
    }
};
} // namespace

bool isPackedCollision(const void *data, std::size_t bytes)
{
    return data && bytes >= sizeof(magic) && std::memcmp(data, magic, sizeof(magic)) == 0;
}

std::vector<std::uint8_t> packCollision(const collision::Area &area)
{
    require(area.meshes.size() <= maxMeshes && area.actors.size() <= maxActors, "Too many collision records");
    Word shapes = 0;
    for (const auto &actor : area.actors) {
        require(actor.shapes.size() <= maxShapes - shapes, "Too many collision shapes");
        shapes += Word(actor.shapes.size());
    }
    Writer output;
    auto &bytes = output.out;
    bytes.resize(headerBytes);
    MeshBudget budget;
    for (const auto &mesh : area.meshes) {
        budget.consume(mesh.points.size(), mesh.indices.size());
        output.word(Word(mesh.points.size()));
        output.word(Word(mesh.indices.size()/3));
        output.word(mesh.flipNormals, 1);
        for (const auto point : mesh.points) {
            validate(point);
            output.vector(point);
        }
        const auto width = indexWidth(mesh.points.size());
        for (const auto index : mesh.indices) {
            require(index >= 0 && std::size_t(index) < mesh.points.size(), "Invalid collision index");
            output.word(Word(index), width);
        }
    }
    for (const auto &actor : area.actors) {
        output.word(Word(actor.shapes.size()));
        output.word(Word(actor.objectId));
        output.word(Word(actor.roomId));
        output.word(Word(actor.soundMaterial));
        output.word(actor.actorGroup);
        output.word(actor.actorFlags);
        output.pose(actor.pose);
        for (const auto &shape : actor.shapes) output.shape(shape, area.meshes.size());
    }

    Writer header;
    header.out.assign(magic, magic + sizeof(magic));
    header.word(version);
    header.word(Word(bytes.size()));
    header.word(Word(area.meshes.size()));
    header.word(Word(area.actors.size()));
    header.word(shapes);
    header.word(checksum(bytes.data() + headerBytes, bytes.size() - headerBytes));
    std::copy(header.out.begin(), header.out.end(), bytes.begin());
    return std::move(output.out);
}

collision::Area unpackCollision(const void *data, std::size_t bytes)
{
    require(isPackedCollision(data, bytes) && bytes >= headerBytes && bytes <= maxBytes, "Invalid collision pack");
    Reader input{static_cast<const Byte *>(data) + sizeof(magic), bytes - sizeof(magic)};
    require(input.word() == version && input.word() == bytes, "Unknown or incomplete collision pack");
    const Word meshes = input.word(), actors = input.word();
    Word shapes = input.word();
    const Word expected = input.word();
    // Smallest valid mesh, actor and shape records are 48, 26 and 29 bytes.
    require(meshes <= maxMeshes && actors <= maxActors && shapes <= maxShapes &&
            48*meshes + 26*actors + 29*shapes <= input.remaining, "Invalid collision record counts");
    require(checksum(input.data, input.remaining) == expected, "Collision record checksum mismatch");

    collision::Area result;
    MeshBudget budget;
    result.meshes.resize(meshes);
    for (auto &mesh : result.meshes) {
        const Word points = input.word(), triangles = input.word(), flags = input.word(1);
        require(flags <= 1 && triangles <= maxIndices/3, "Invalid collision mesh header");
        const Word indices = triangles * 3;
        budget.consume(points, indices);
        mesh.flipNormals = flags != 0;
        input.geometry(mesh, points, indices);
    }
    result.actors.resize(actors);
    for (auto &actor : result.actors) {
        const Word count = input.word();
        actor.objectId = input.id();
        actor.roomId = input.id();
        actor.soundMaterial = input.id();
        actor.actorGroup = input.word();
        actor.actorFlags = input.word();
        actor.pose = input.pose();
        require(count <= shapes && 29*count <= input.remaining, "Invalid shape count");
        shapes -= count;
        actor.shapes.resize(count);
        for (auto &shape : actor.shapes) input.shape(shape, meshes);
    }
    require(!shapes && !input.remaining, "Trailing or missing collision records");
    return result;
}
} // namespace dao::vita
