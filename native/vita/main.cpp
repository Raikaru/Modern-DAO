// Synthetic scenes only. The host and handheld run the same workloads.
#include "physics/cloth.h"
#include "physics/queries.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef DAO_VITA
#include "vita.h"
constexpr const char *platform = "vita";
#else
#include <chrono>
constexpr const char *platform = "host";
namespace device {
std::uint64_t micros()
{
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
} // namespace device
#endif

namespace {
using namespace dao::collision;
namespace settings = dao::port::physics;

// The optional token lets an external collector distinguish a completed
// run from a previous file. Neither the token nor the CSV contains a path.
std::string runId(const char *path)
{
    auto *file = path ? std::fopen(path, "rb") : nullptr;
    if (!file) return "manual";
    char bytes[35];
    size_t size = std::fread(bytes, 1, sizeof(bytes), file);
    const bool valid = !std::ferror(file);
    std::fclose(file);
    if (!valid || size == sizeof(bytes)) return "manual";
    if (size && bytes[size-1] == '\n') {
        --size;
        if (size && bytes[size-1] == '\r') --size;
    }
    if (size != 32) return "manual";
    for (size_t i = 0; i < size; ++i) {
        const char c = bytes[i];
        if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return "manual";
    }
    return std::string(bytes, size);
}

bool finite(Vec3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
bool near(float a, float b) { return std::abs(a - b) < .002f; }

struct Sample {
    bool finite, correct;
};

struct Result {
    unsigned iterations = 0, items = 0, finite = 0, correct = 0;
    std::uint64_t elapsed = 0;

    bool passed() const { return iterations && finite == iterations && correct == iterations && elapsed > 0; }
};

template<class Run>
Result measure(unsigned iterations, unsigned items, Run run)
{
    Result result{iterations, items};
    const auto start = device::micros();
    for (unsigned i = 0; i < iterations; ++i) {
        const Sample sample = run(i);
        result.finite += sample.finite;
        result.correct += sample.finite && sample.correct;
        if (!sample.finite) break; // never pass a non-finite pose into the next step
    }
    result.elapsed = device::micros() - start;
    return result;
}

Shape box(Vec3 center, Vec3 half)
{
    Shape s;
    s.local.position = center;
    s.extents = half;
    s.mask = 0x20;
    return s;
}

Area room()
{
    Area area;
    auto &actor = area.actors.emplace_back();
    actor.objectId = 71;
    actor.shapes.push_back(box({0,0,-.5f}, {10,10,.5f}));
    actor.shapes.push_back(box({3.25f,0,1.5f}, {.25f,4,1.5f}));
    actor.shapes.push_back(box({0,0,.125f}, {.5f,2,.125f}));
    return area;
}

Result rays()
{
    Area area;
    area.meshes.push_back({{{-6,-6,0}, {6,-6,0}, {6,6,0}, {-6,6,0}}, {0,1,2, 0,2,3}});
    auto &actor = area.actors.emplace_back();
    Shape floor;
    floor.kind = Kind::mesh;
    floor.mask = 0x20;
    actor.shapes.push_back(floor);
    for (int y = -4; y <= 4; ++y)
        for (int x = -4; x <= 4; ++x)
            actor.shapes.push_back(box({float(x),float(y),.125f}, {.25f,.25f,.125f}));
    const World world(area);
    QueryFilter filter;
    filter.include = 0x20;
    return measure(1024, 1, [&](unsigned i) {
        const bool center = !(i % 2);
        const float x = float((i/2)%9) - 4 + (center ? 0.f : .5f);
        const float y = float((i/18)%9) - 4;
        const auto h = raycastClosest(world, {x,y,4}, {0,0,-5}, filter);
        if (!h) return Sample{false, false};
        return Sample{finite(h->point) && finite(h->normal) && std::isfinite(h->distance),
                      h->kind == (center ? Kind::box : Kind::mesh) && h->normal.z > .99f &&
                      near(h->distance, center ? 3.75f : 4.f)};
    });
}

Result sweeps()
{
    const World world(room());
    return measure(384, 1, [&](unsigned i) {
        Pose start;
        start.position = {1, float(i%13)*.25f-1.5f, 1};
        const auto shape = i%3 == 0 ? QueryShape::sphere(start.position, .15f) :
                           i%3 == 1 ? QueryShape::capsule(start.position, {1,start.position.y,2}, .15f) :
                                      QueryShape::box(start, {.15f,.15f,.15f});
        const auto hits = sweep(world, shape, {3,0,0});
        if (hits.empty()) return Sample{false, false};
        const auto &h = hits.front();
        return Sample{finite(h.point) && finite(h.normal) && std::isfinite(h.distance),
                      hits.size() == 1 && h.objectId == 71 && h.info.shape == 1 &&
                      near(h.distance, 1.85f) && h.normal.x < -.99f};
    });
}

Result walking()
{
    const World world(room());
    const auto cap = settings::creatureCapsule(1.6f, .35f, true);
    Vec3 p{};
    return measure(4*96, 1, [&](unsigned i) {
        const unsigned frame = i%96;
        if (!frame) p = {-2,0,cap.centerAboveFeet};
        const auto move = world.move(cap, p, .0625f, 0);
        p = move.center;
        bool ok = move.ground && !move.ceiling && near(p.y, 0);
        if (frame == 31) ok &= near(p.x, 0) && near(p.z, cap.centerAboveFeet + .25f);
        if (frame == 95) ok &= move.side && near(p.x, 3-cap.radius-settings::controllerSkin) &&
                              near(p.z, cap.centerAboveFeet);
        return Sample{finite(p) && finite(move.normal), ok};
    });
}

Result bodies(bool sleeping)
{
    Area area;
    area.actors.emplace_back().shapes.push_back(box({0,0,-.5f}, {10,10,.5f}));
    World world(area);
    world.configure(settings::maxStep, 1, false);
    BodyOptions options;
    options.type = BodyType::dynamic;
    options.allowSleep = options.asleep = sleeping;
    options.restitution = 0;
    Shape sphere;
    sphere.kind = Kind::sphere;
    sphere.radius = .25f;
    sphere.group = 1;
    Actor actor;
    actor.shapes.push_back(sphere);
    constexpr unsigned count = 32;
    BodyId ids[count];
    for (unsigned i = 0; i < count; ++i) {
        actor.pose.position = {float(i%8)-3.5f, float(i/8)-1.5f, sleeping ? .25f : 2.f};
        ids[i] = world.createBody(actor, options);
    }
    return measure(120, count, [&](unsigned i) {
        if (!sleeping && i && i%30 == 0)
            for (auto id : ids) world.setVelocity(id, {0,0,3});
        world.submit(settings::maxStep);
        bool valid = true, ok = world.finish() == 1;
        for (auto id : ids) {
            const auto state = world.state(id);
            valid &= finite(state.position) && finite(state.velocity) && finite(state.angularVelocity);
            ok &= state.asleep == sleeping;
            if (sleeping) {
                ok &= near(state.position.z, .25f) && near(state.velocity.z, 0);
            } else {
                ok &= state.position.z > .05f && state.position.z <= 2;
                if (i == 0) ok &= state.velocity.z < 0;
                if (i%30 == 29) ok &= state.position.z < .3f;
                if (i && i%30 == 0) ok &= state.velocity.z > 0;
            }
        }
        return Sample{valid, ok};
    });
}

Result cloth()
{
    constexpr unsigned width = 8, particles = width*width;
    std::vector<Vec3> points;
    std::vector<unsigned> indices;
    for (unsigned y = 0; y < width; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            points.push_back({.125f*x,.125f*y,1.5f});
            const unsigned a = y*width + x;
            if (x+1 < width && y+1 < width)
                indices.insert(indices.end(), {a,a+1,a+width, a+1,a+width+1,a+width});
        }
    }
    const auto bytes = Cloth::cook({particles, unsigned(indices.size()/3), points.data(), indices.data(),
                                   sizeof(Vec3), sizeof(unsigned), 0});
    ClothSettings config;
    config.damping = .1f;
    config.sleepSpeed = 0;
    auto sheet = Cloth::create(bytes.data(), bytes.size(), {}, config);
    if (!sheet || !sheet->pin(0, points[0]) || !sheet->pin(width-1, points[width-1]))
        throw std::runtime_error("cannot create or pin cloth");
    return measure(90, particles, [&](unsigned i) {
        bool ok = sheet->step(1.f/60, {0,0,settings::gravity});
        const auto &p = sheet->positions();
        const auto &n = sheet->normals();
        if (p.size() != particles || n.size() != particles) return Sample{false, false};
        bool valid = true;
        for (unsigned k = 0; k < particles; ++k) valid &= finite(p[k]) && finite(n[k]);
        ok &= near(p.front().z, 1.5f) && near(p[width-1].z, 1.5f);
        if (i == 89) ok &= p.back().z < 1.4f && p.back().z > 0;
        return Sample{valid, ok};
    });
}
} // namespace

int main(int argc, char **argv)
{
#ifdef DAO_VITA
    (void)argc;
    (void)argv;
    device::start();
    const char *path = device::results;
    const auto token = runId(device::marker);
#else
    if (argc > 3) {
        std::fprintf(stderr, "usage: dao_physics_smoke [results.csv [run.txt]]\n");
        return 2;
    }
    const char *path = argc >= 2 ? argv[1] : "results.csv";
    const auto token = runId(argc == 3 ? argv[2] : nullptr);
#endif
    const auto temporary = std::string(path) + ".tmp";
    auto *file = std::fopen(temporary.c_str(), "wb");
    bool saved = file && std::fputs("run_id,pass,platform,box3d_revision,disable_simd,workload,iterations,items_per_iteration,"
                                    "finite,correct,elapsed_us,status\n", file) >= 0;
    struct Test { const char *name; Result (*run)(); };
    const Test tests[] = {{"rays", rays}, {"sweeps", sweeps}, {"walking", walking},
                          {"active", [] { return bodies(false); }},
                          {"sleeping", [] { return bodies(true); }}, {"cloth", cloth}};
    bool passed = true;
    for (unsigned pass = 1; pass <= 3; ++pass) {
        for (unsigned row = 0; row < sizeof(tests)/sizeof(tests[0]); ++row) {
            const auto &test = tests[row];
            Result r;
            try {
                r = test.run();
            } catch (const std::exception &e) {
                std::fprintf(stderr, "%s failed (%s)\n", test.name, e.what());
            }
            const char *status = r.passed() ? "PASS" : "FAIL";
            passed &= r.passed();
            const auto elapsed = static_cast<unsigned long long>(r.elapsed);
            if (saved) {
                saved = std::fprintf(file, "%s,%u,%s,%s,%d,%s,%u,%u,%u,%u,%llu,%s\n", token.c_str(), pass,
                                     platform, DAO_BOX_REVISION, DAO_BOX_SCALAR, test.name, r.iterations, r.items,
                                     r.finite, r.correct, elapsed, status) > 0 && std::fflush(file) == 0;
            }
#ifdef DAO_VITA
            device::row(pass, row, test.name, r.passed(), r.elapsed);
#else
            std::printf("%u %s %-8s %u/%u correct, %u finite, %llu us\n", pass, status, test.name, r.correct,
                        r.iterations, r.finite, elapsed);
#endif
        }
    }
    if (file && std::fclose(file) != 0) saved = false;
#ifdef DAO_VITA
    if (saved) saved = device::publish(temporary.c_str());
    device::finish(passed, saved);
#else
    if (saved) saved = std::rename(temporary.c_str(), path) == 0;
    if (!saved && file) std::remove(temporary.c_str());
    if (!saved) std::fprintf(stderr, "Could not write %s\n", path);
#endif
    return !saved ? 2 : passed ? 0 : 1;
}
