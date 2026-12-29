// Standalone cloth checks, optionally followed by the same private PC
// records and 60-step experiment used by probes/cloth.cpp.
#include "physics/cloth.h"
#include <Physics/MeshFootprint.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace dao::collision;
using Bytes = std::vector<unsigned char>;
constexpr float dt = 1.f / 60;
constexpr Vec3 gravity{0, 0, -9.81f};

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

float distance(Vec3 a, Vec3 b)
{
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}

void word(Bytes &bytes, unsigned offset, unsigned value)
{
    std::memcpy(bytes.data() + offset, &value, 4);
}

Bytes square()
{
    struct Vertex { Vec3 pos; float uv[2]; };
    const Vertex points[] = {{{0, 0, 0}, {}}, {{1, 0, 0}, {}}, {{1, 1, 0}, {}}, {{0, 1, 0}, {}}};
    const std::uint16_t indices[] = {0, 1, 2, 0, 2, 3};
    return Cloth::cook({4, 2, points, indices, sizeof(Vertex), sizeof(indices[0]), .0001f});
}

Cloth squareCloth(const ClothSettings &settings = {}, const Pose &pose = {})
{
    auto bytes = square();
    auto cloth = Cloth::create(bytes.data(), bytes.size(), pose, settings);
    check(bool(cloth), "read geometry-only cloth");
    return std::move(*cloth);
}

void streams()
{
    auto bytes = square();
    check(bytes.size() == 104, "cook strided vertices and short indices");
    std::memcpy(bytes.data(), "NXS\001CLTH", 8);
    word(bytes, 8, 3);
    auto cloth = Cloth::create(bytes.data(), bytes.size());
    check(cloth && cloth->positions().size() == 4 && cloth->indices() == std::vector<unsigned>{0,1,2,0,2,3},
          "read PC CLTH v3 geometry");
    check(!Cloth::create(nullptr, bytes.size()), "null record");
    for (size_t size = 0; size < bytes.size(); ++size)
        check(!Cloth::create(bytes.data(), size), "truncated record");
    for (auto offset : {0,4,8,12,16,20,24,28,72,76,80,100}) {
        auto invalid = bytes;
        word(invalid, offset, UINT32_MAX);
        check(!Cloth::create(invalid.data(), invalid.size()), "invalid word or nonfinite coordinate");
    }
    for (auto [offset, value] : {std::pair{20, 0xbf800000u}, {76, 0u}, {100, 4u}}) {
        auto invalid = bytes;
        word(invalid, offset, value);
        check(!Cloth::create(invalid.data(), invalid.size()), "invalid count, index or weld");
    }
    bytes.resize(120, 0xee);
    check(bool(Cloth::create(bytes.data(), bytes.size())), "ignore nonportable solver tables");

    unsigned indices[] = {0,1,2};
    const Vec3 points[] = {{0,0,0}, {1,0,0}, {0,1,0}};
    const ClothSource input{3, 1, points, indices, 12, 4, 0};
    check(!Cloth::cook(input).empty(), "cook 32-bit indices");
    indices[2] = 3;
    check(Cloth::cook(input).empty(), "reject invalid cooker index");
}

struct Output {
    struct Vertex { Vec3 p; unsigned uv = 0x12345678; Vec3 n; };
    struct Index { unsigned value = UINT32_MAX, sentinel = 0xa5a5a5a5; };
    std::vector<Vertex> vertices;
    std::vector<Index> indices;
    std::vector<unsigned> parents;
    unsigned nv = 0, ni = 0, np = 0;
    Physics::MeshFootprint view;

    explicit Output(const Cloth &c) : vertices(c.positions().size()), indices(c.indices().size()), parents(vertices.size())
    {
        view.verticesPosBegin = &vertices.front().p;
        view.verticesNormalBegin = &vertices.front().n;
        view.verticesPosByteStride = view.verticesNormalByteStride = sizeof(Vertex);
        view.maxVertices = static_cast<unsigned>(vertices.size());
        view.numVerticesPtr = &nv;
        view.indicesBegin = &indices.front().value;
        view.maxIndices = static_cast<unsigned>(indices.size());
        view.indicesByteStride = sizeof(Index);
        view.numIndicesPtr = &ni;
        view.parentIndicesBegin = parents.data();
        view.maxParentIndices = view.maxVertices;
        view.parentIndicesByteStride = 4;
        view.numParentIndicesPtr = &np;
    }

    void validate(const Cloth &c)
    {
        check(c.write(view), "write interleaved result");
        check(nv == vertices.size() && ni == indices.size() && np == nv, "mesh counts");
        const auto bounds = c.bounds();
        for (size_t i = 0; i < vertices.size(); ++i) {
            auto v = vertices[i];
            check(v.uv == 0x12345678 && parents[i] == i, "UV or parent overwritten");
            check(distance(v.p, c.positions()[i]) == 0 && distance(v.n, c.normals()[i]) == 0, "render delta");
            check(std::abs(distance(v.n, {}) - 1) < 1e-4f, "non-unit normal");
            check(distance(bounds.center, v.p) <= bounds.radius + 1e-4f, "bounds exclude a vertex");
        }
        for (size_t i = 0; i < indices.size(); ++i)
            check(indices[i].value == c.indices()[i] && indices[i].value < nv &&
                  indices[i].sentinel == 0xa5a5a5a5, "strided index or topology");
    }
};

void motion()
{
    ClothSettings s;
    s.gravity = false;
    s.bend = .3f;
    s.damping = .05f;
    Pose pose{{0,1,0}, {-1,0,0}, {0,0,1}, {4,5,6}};
    auto c = squareCloth(s, pose);
    check(distance(c.positions()[2], {3,6,6}) == 0 && c.normals()[0].z == 1, "world pose or winding");
    check(!c.pin(4, {}) && !c.pin(0, {NAN,0,0}), "invalid pin");
    Output out(c);
    out.view.maxVertices--;
    check(!c.write(out.view) && out.nv == 0 && out.ni == 0 && out.indices[0].value == UINT32_MAX,
          "short output view must not write");
    out.view.maxVertices++;
    out.view.verticesNormalByteStride = 8;
    check(!c.write(out.view), "short normal stride");
    out.view.verticesNormalByteStride = sizeof(Output::Vertex);
    out.validate(c);

    const auto start = c.positions();
    check(c.step(dt, gravity) && distance(start[3], c.positions()[3]) == 0, "disabled gravity");
    c.sleep();
    c.setAcceleration({0, 0, 7});
    check(!c.step(dt, gravity) && c.sleeping(), "sleep");
    c.wake(.4f);
    c.setFrozen(true);
    check(c.frozen() && !c.step(dt, gravity), "static mode");
    c.setFrozen(false);
    c.pin(0, start[0]);
    c.pin(1, start[1]);
    for (int i = 0; i < 60; ++i) c.step(dt, gravity);
    check(c.positions()[2].z > 6.1f && distance(start[0], c.positions()[0]) == 0, "wind and anchor");
    check(distance(c.reactionImpulse(1), {}) > 0, "two-way reaction");
    const Vec3 target{4, 6, 7};
    c.pin(1, target);
    c.step(dt * 2, gravity);
    check(distance(c.positions()[1], target) == 0, "moving pin");
    c.release(1);
    c.step(dt, gravity);
    check(distance(c.positions()[1], target) > .001f, "detached pin");
    out.validate(c);

    auto falling = squareCloth();
    falling.step(dt, gravity);
    check(std::abs(falling.positions()[3].z - gravity.z * dt * dt) < 1e-6f, "free fall");
    auto held = squareCloth();
    for (unsigned i = 0; i < 4; ++i) held.pin(i, held.positions()[i]);
    held.step(dt, gravity);
    float force = 0;
    for (unsigned i = 0; i < 4; ++i) force += held.reactionImpulse(i).z / dt;
    check(std::abs(force - gravity.z) < 1e-5f, "unit area support force");
    for (unsigned i = 0; i < 60; ++i) held.step(dt, gravity);
    check(held.sleeping(), "settled cloth should sleep");
    held.pin(0, {0, 0, 1});
    check(held.step(dt, gravity) && held.positions()[0].z == 1, "moved support wakes cloth");
}

void attachments()
{
    Pose p{{0, 1, 0}, {0, 0, 1}, {1, 0, 0}, {-3, 2, 5}};
    Shape shape;
    shape.kind = Kind::capsule;
    shape.radius = .2f;
    shape.height = 2;
    const auto top = Cloth::overlap(shape, p, {-3,2,6.25f}, .1f);
    check(top && distance(*top, {0,1.25f,0}) == 0, "capsule hemisphere and cloth thickness");
    check(!Cloth::overlap(shape, p, {-3,2,6.26f}, .1f), "outside capsule");
    shape.height = -1;
    check(!Cloth::overlap(shape, p, {-3,2,5}, .1f), "invalid capsule");
    p.position.x = 3;
    check(distance(Cloth::transform(p, *top), {3,2,6.25f}) == 0, "local to world pin");
    shape.kind = Kind::box;
    shape.extents = {.1f,.2f,.3f};
    check(bool(Cloth::overlap(shape, p, {3.32f,2,5}, .06f)), "oriented box");
    check(!Cloth::overlap(shape, p, {3.33f,2.13f,5}, .08f), "outside rounded box corner");
    shape.kind = Kind::sphere;
    check(bool(Cloth::overlap(shape, p, {3,2.19f,5}, 0)) &&
          !Cloth::overlap(shape, p, {3,2.23f,5}, 0), "sphere overlap");
}

// Private game data crosses the pipe from cloth_assets.py only for the
// duration of this process. All values are little-endian.
template<typename T> T readPacket()
{
    T value;
    check(std::fread(&value, sizeof(T), 1, stdin) == 1, "short attachment packet");
    return value;
}

void authored()
{
    static_assert(sizeof(Pose) == 48 && sizeof(Vec3) == 12);
    const auto count = readPacket<std::uint32_t>();
    check(count > 0, "no authored cloths");
    unsigned attached = 0;
    float drift = 0;
    for (unsigned record = 0; record < count; ++record) {
        const auto size = readPacket<std::uint32_t>();
        const auto shapes = readPacket<std::uint32_t>();
        check(size > 0 && size <= (256u << 20) && shapes > 0, "invalid attachment packet");
        const auto thickness = readPacket<float>();
        ClothSettings s;
        s.density = readPacket<float>();
        s.stretch = readPacket<float>();
        s.bend = readPacket<float>();
        s.damping = readPacket<float>();
        s.wakeTime = readPacket<float>();
        s.sleepSpeed = readPacket<float>();
        s.iterations = readPacket<std::uint32_t>();
        s.gravity = readPacket<unsigned char>() != 0;
        if (!readPacket<unsigned char>()) s.bend = 0;
        if (!readPacket<unsigned char>()) s.damping = 0;
        const auto pose = readPacket<Pose>();
        Bytes bytes(size);
        check(std::fread(bytes.data(), 1, size, stdin) == size, "short cloth packet");
        auto cloth = Cloth::create(bytes.data(), bytes.size(), pose, s);
        check(bool(cloth), "invalid authored fabric");
        const auto start = cloth->positions();
        std::vector<bool> fixed(start.size());
        for (unsigned k = 0; k < shapes; ++k) {
            Shape shape;
            shape.kind = static_cast<Kind>(readPacket<std::uint32_t>());
            const auto support = readPacket<Pose>();
            shape.extents = readPacket<Vec3>();
            shape.radius = readPacket<float>();
            shape.height = readPacket<float>();
            for (size_t i = 0; i < start.size(); ++i) {
                if (auto local = Cloth::overlap(shape, support, start[i], thickness)) {
                    check(cloth->pin(i, Cloth::transform(support, *local)), "pin authored support");
                    fixed[i] = true;
                }
            }
        }
        const auto pins = std::count(fixed.begin(), fixed.end(), true);
        check(pins > 0, "cloth missed its support");
        attached += static_cast<unsigned>(pins);
        Output output(*cloth);
        float motion = 0;
        for (unsigned step = 0; step < 300; ++step) {
            cloth->setAcceleration({2.25f * std::sin(.04f * step), 1, 0});
            cloth->step(1.f / 30.f, {0, 0, -9.8f});
            output.validate(*cloth);
            for (size_t i = 0; i < start.size(); ++i) {
                auto &maximum = fixed[i] ? drift : motion;
                maximum = std::max(maximum, distance(start[i], cloth->positions()[i]));
            }
        }
        check(motion > 1e-5f && drift < 1e-4f, "authored cloth motion or support drift");
    }
    check(std::fgetc(stdin) == EOF, "trailing attachment data");
    std::printf("Replayed %u authored cloths, %u attached vertices, %u steps, largest drift %.8g\n",
                count, attached, count * 300, drift);
}

void records(const char *file, const char *control)
{
    std::ifstream input(file, std::ios::binary);
    check(bool(input), "open meshes.bin");
    std::ifstream reference;
    std::string line;
    if (control) {
        reference.open(control);
        check(bool(std::getline(reference, line)), "open cloth.csv");
    }
    unsigned index = 0, count = 0, vertices = 0;
    float maxDelta = 0;
    double sum = 0;
    while (input.peek() != EOF) {
        char tag[4];
        unsigned size;
        check(input.read(tag, 4) && input.read(reinterpret_cast<char *>(&size), 4) &&
              size >= 12 && size <= (256u << 20), "invalid mesh record");
        if (std::memcmp(tag, "CLTH", 4)) {
            input.seekg(size, std::ios::cur);
        } else {
            Bytes bytes(size);
            check(bool(input.read(reinterpret_cast<char *>(bytes.data()), size)), "read cloth record");
            auto cloth = Cloth::create(bytes.data(), bytes.size());
            check(bool(cloth), "decode cloth record");
            const auto start = cloth->positions();
            Output output(*cloth);
            cloth->pin(0, start.front());
            float motion = 0;
            for (unsigned step = 0; step < 60; ++step) {
                cloth->step(dt, gravity);
                output.validate(*cloth);
                check(distance(start[0], cloth->positions()[0]) == 0, "anchor drift");
                for (size_t i = 1; i < start.size(); ++i)
                    motion = std::max(motion, distance(start[i], cloth->positions()[i]));
            }
            check(std::isfinite(motion) && motion > .00001f, "cloth did not move");
            if (control) {
                unsigned id, nv, ni, frames;
                float peak;
                check(std::getline(reference, line) &&
                      std::sscanf(line.c_str(), "%u,%u,%u,%u,%f", &id, &nv, &ni, &frames, &peak) == 5 &&
                      id == index && nv == output.nv && ni == output.ni && frames == 60 && std::isfinite(peak),
                      "mismatched reference record");
                const float delta = std::abs(peak - motion);
                maxDelta = std::max(delta, maxDelta);
                sum += delta;
            }
            vertices += output.nv;
            ++count;
        }
        ++index;
    }
    check(count && (!control || !std::getline(reference, line)), "missing cloth records");
    std::printf("Simulated %u cloths, %u vertices, %u steps. No drift or buffer delta.\n",
                count, vertices, count * 60);
    if (control) std::printf("Absolute peak displacement differences: mean %.7g, max %.7g\n",
                             sum / count, maxDelta);
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc > 3) return 2;
        streams();
        motion();
        attachments();
        std::puts("Portable cloth stream, motion, attachment and render tests passed.");
        if (argc == 2 && !std::strcmp(argv[1], "--attachments")) authored();
        else if (argc > 1) records(argv[1], argc > 2 ? argv[2] : nullptr);
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Cloth test failed: %s\n", error.what());
        return 1;
    }
}
