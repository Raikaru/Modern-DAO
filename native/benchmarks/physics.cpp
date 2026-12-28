// CPU comparison of the two public adapters on identical, local inputs.
// This executable is deliberately separate from CTest. Run on an idle CPU.
#include "area_observer.h"
#include "reference.h"
#include "physics/world.h"
#include <Port/Providers/PhysXSimulation.h>
#include <box3d/base.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <utility>

namespace {
using namespace dao::collision;
namespace settings = dao::port::physics;
namespace fs = std::filesystem;
using physics_test::check;
using physics_test::Engine;
using physics_test::Observer;
namespace Format = physics_test::Format;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<unsigned char>;
using dao::test::Reference;
using dao::port::simulation::Simulation;

struct Measurement {
    long long nanoseconds;
    double result;
};

template<class F> Measurement measure(F operation)
{
    const auto start = Clock::now();
    const double checksum = operation();
    const auto end = Clock::now();
    check(std::isfinite(checksum), "nonfinite benchmark output");
    return {std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count(), checksum};
}

struct Log {
    std::ofstream file;
    int trials;
    unsigned sequence = 0;

    Log(const fs::path &path, int count) : file(path), trials(count)
    {
        check(bool(file), "cannot create results file");
        file << "task,scene,trial,backend,first,operations,nanoseconds,checksum\n";
        file.precision(15);
    }

    template<class A, class B> void compare(const char *task, const std::string &name, size_t count, A physx, B box)
    {
        check(count > 0, "empty benchmark batch");
        // An unrecorded warmup for each engine, then balanced paired trials.
        physx();
        box();
        for (int i = 0; i < trials; ++i) {
            const bool reversed = (sequence++ % 2) != 0;
            Measurement a{}, b{};
            if (reversed) {
                b = box();
                a = physx();
            } else {
                a = physx();
                b = box();
            }
            auto write = [&](const char *backend, bool first, Measurement m) {
                file << task << ',' << name << ',' << i << ',' << backend << ',' << first << ','
                     << count << ',' << m.nanoseconds << ',' << m.result << '\n';
            };
            write("PhysX", !reversed, a);
            write("Box3D", reversed, b);
        }
        file.flush();
        check(file.good(), "cannot write results");
    }
};

NxScene *makeScene(Engine &engine)
{
    NxSceneDesc desc;
    desc.flags = NX_SF_DISABLE_SCENE_MUTEX;
    desc.gravity = NxVec3(0, 0, settings::gravity);
    desc.maxTimestep = settings::maxStep;
    desc.maxIter = settings::maxIterations;
    auto *scene = engine.sdk->createScene(desc);
    check(scene, "scene creation");
    auto *material = scene->getMaterialFromIndex(0);
    material->setRestitution(settings::restitution);
    material->setDynamicFriction(settings::friction);
    material->setStaticFriction(settings::friction);
    for (unsigned a = 0; a < 32; ++a)
        for (unsigned b = a; b < 32; ++b)
            scene->setGroupCollisionFlag(a, b, (settings::contacts(a) & settings::groupBit(b)) != 0);
    return scene;
}

struct Scene : Observer {
    Engine &engine;
    NxScene *scene;
    std::vector<NxTriangleMesh *> owned;

    void NXU_notifyTriangleMesh(NxTriangleMesh *mesh, const char *name) override
    {
        owned.push_back(mesh);
        Observer::NXU_notifyTriangleMesh(mesh, name);
    }

    Scene(Engine &e, const Bytes &bytes) : engine(e), scene(makeScene(e))
    {
        Format::Data data;
        Bytes nxu;
        check(Format::Parse(bytes.data(), bytes.size(), data) &&
              Format::Collection(data, NX_SDK_VERSION_NUMBER, nxu), "invalid scene");
        decode(data);
        NXU::setErrorReport(this);
        auto *collection = NXU::loadCollection("Static Physics", NXU::FT_BINARY, nxu.data(), int(nxu.size()));
        check(collection, "load scene");
        const bool ok = NXU::instantiateCollection(collection, *e.sdk, scene, nullptr, this);
        NXU::releaseCollection(collection);
        NXU::releasePersistentMemory();
        NXU::setErrorReport(nullptr);
        check(ok && !links && !failures && actorRecords == data.actorCount && shapeRecords == data.shapeCount,
              "incomplete scene");
    }

    ~Scene()
    {
        engine.sdk->releaseScene(*scene);
        for (auto *mesh : owned) engine.sdk->releaseTriangleMesh(*mesh);
    }
};

Bytes load(const fs::path &path)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    auto n = f.tellg();
    check(n > 0 && n <= 268435456, "input length");
    f.seekg(0);
    Bytes bytes(static_cast<size_t>(n));
    check(bool(f.read(reinterpret_cast<char *>(bytes.data()), n)), "input read");
    return bytes;
}

struct Query {
    Vec3 origin;
    int hit;
    float distance;
};

std::vector<Query> rays(const fs::path &path)
{
    std::ifstream f(path);
    std::string line;
    check(bool(std::getline(f, line)), "ray header");
    std::vector<Query> inputs;
    while (std::getline(f, line)) {
        Query q;
        check(std::sscanf(line.c_str(), "%f,%f,%f,%d,%f", &q.origin.x, &q.origin.y, &q.origin.z,
                          &q.hit, &q.distance) == 5, "ray");
        inputs.push_back(q);
    }
    check(inputs.size() == 1024, "ray count");
    return inputs;
}

void compareRays(Log &log, const std::string &name, const std::vector<Query> &queries, Scene &px, World &world)
{
    constexpr int repeat = 8;
    log.compare("ray", name, repeat * queries.size(), [&] {
        return measure([&] {
            double sum = 0;
            for (int i = 0; i < repeat; ++i)
                for (const auto &q : queries) {
                    const auto &p = q.origin;
                    NxRay ray(NxVec3(p.x, p.y, p.z), NxVec3(0, 0, -1));
                    NxRaycastHit hit;
                    const NxShape *s = px.scene->raycastClosestShape(ray, NX_ALL_SHAPES, hit, 0xffffffff, 2048);
                    if (s) sum += hit.distance + int(s->getType());
                }
            return sum;
        });
    }, [&] {
        return measure([&] {
            double sum = 0;
            for (int i = 0; i < repeat; ++i)
                for (const auto &q : queries) {
                    auto hit = world.ray(q.origin, {0, 0, -2048});
                    if (hit) sum += hit->distance + int(hit->kind);
                }
            return sum;
        });
    });
}

struct Command {
    NxVec3 start;
    float dx, dy;
    bool reset;
};

void runMoves(Log &log, const char *task, const std::string &name, Reference &ref, const World &world,
              const std::vector<Command> &commands)
{
    log.compare(task, name, commands.size(), [&] {
        return measure([&] {
            double sum = 0;
            for (const auto &c : commands) {
                if (c.reset) ref.reset(c.start);
                NxU32 flags;
                bool retry;
                const auto p = ref.walk(c.dx, c.dy, flags, retry);
                sum += p.x + p.y + p.z + flags + retry;
            }
            return sum;
        });
    }, [&] {
        return measure([&] {
            double sum = 0;
            Vec3 p{};
            for (const auto &c : commands) {
                if (c.reset) p = {c.start.x, c.start.y, c.start.z};
                const auto m = world.move(ref.capsule, p, c.dx, c.dy);
                p = m.center;
                sum += p.x + p.y + p.z + m.side + 2 * m.ceiling + 4 * m.ground + m.retried;
            }
            return sum;
        });
    });
}

void compareArea(Log &log, Engine &engine, const fs::path &bin, const fs::path &controls, const fs::path &routes)
{
    const auto name = bin.stem().string();
    const auto bytes = load(bin);
    const auto queries = rays(controls / (name + ".csv"));
    log.compare("load", name, 1, [&] {
        std::unique_ptr<Scene> px;
        check(engine.sdk->getNbTriangleMeshes() == 0, "PhysX mesh cache not empty before load");
        return measure([&] {
            px = std::make_unique<Scene>(engine, bytes);
            return px->shapes;
        });
    }, [&] {
        std::unique_ptr<World> world;
        return measure([&] {
            world = std::make_unique<World>(Area::decode(bytes.data(), bytes.size()));
            return world->shapeCount();
        });
    });
    Scene px(engine, bytes);
    World world(Area::decode(bytes.data(), bytes.size()));
    check(px.shapes == world.shapeCount(), "different geometry counts");
    compareRays(log, name, queries, px, world);
    {
        Reference ref(*px.scene);
        std::vector<Command> commands;
        for (const auto &q : queries) {
            if (!q.hit) continue;
            NxVec3 start(q.origin.x, q.origin.y, q.origin.z);
            start.z += ref.capsule.centerAboveFeet + .25f - q.distance;
            commands.push_back({start, 0, 0, true});
            for (const float step : {.125f, -.125f}) {
                commands.push_back({start, step, 0, true});
                commands.push_back({start, 0, step, true});
            }
        }
        if (!commands.empty()) runMoves(log, "reset_move", name, ref, world, commands);
    }
    if (routes.empty()) return;
    std::ifstream f(routes / (name + ".walk"));
    int party = 0;
    for (std::string line; std::getline(f, line);) {
        NxVec3 p;
        float height, radius, yaw;
        check(std::sscanf(line.c_str(), "%f %f %f %f %f %f", &p.x, &p.y, &p.z, &height, &radius, &yaw) == 6,
              "invalid walk start");
        Reference ref(*px.scene, height, radius);
        p.z += ref.capsule.centerAboveFeet;
        std::vector<Command> commands;
        for (int i = 0; i < 8; ++i) {
            for (int frame = 0; frame < 240; ++frame) {
                const float angle = yaw + i * 0.785398163f + (frame / 60) * 1.570796327f;
                commands.push_back({p, .0625f * std::cos(angle), .0625f * std::sin(angle), frame == 0});
            }
        }
        runMoves(log, "walk", name + "_" + std::to_string(++party), ref, world, commands);
    }
}

void steps(Simulation &s, int count)
{
    for (int i = 0; i < count; ++i) {
        s.submit(settings::maxStep);
        check(s.finish() == 1, "unexpected substep count");
    }
}

void compareBodies(Log &log, Engine &engine, int width, bool asleep)
{
    constexpr int frames = 90;
    const float half = .5f + width;
    const std::string name = std::to_string(width * width) + "_boxes";
    auto pos = [width](int i) {
        return Vec3{(i % width - width/2) * 1.5f, (i / width - width/2) * 1.5f, 4.f + float(i % 5) / 5};
    };
    log.compare(asleep ? "idle" : "active", name, frames, [&] {
        auto *scene = makeScene(engine);
        NxBoxShapeDesc floor;
        floor.dimensions = NxVec3(half, half, .5f);
        floor.group = 5;
        NxActorDesc ground;
        ground.shapes.pushBack(&floor);
        ground.globalPose.t = NxVec3(0, 0, -.5f);
        check(scene->createActor(ground), "reference floor");
        NxBodyDesc body;
        NxBoxShapeDesc box;
        box.dimensions = NxVec3(.5f, .5f, .5f);
        box.group = 1;
        NxActorDesc actor;
        actor.body = &body;
        actor.density = 1;
        actor.shapes.pushBack(&box);
        NxActor *last = nullptr;
        for (int i = 0; i < width * width; ++i) {
            auto p = pos(i);
            actor.globalPose.t = NxVec3(p.x, p.y, p.z);
            last = scene->createActor(actor);
            check(last, "reference body");
        }
        auto simulation = dao::port::simulation::bind(*scene);
        simulation.configure(settings::maxStep, 1, false);
        if (asleep) {
            steps(simulation, 240);
            for (unsigned i = 0; i < scene->getNbActors(); ++i) {
                auto *a = scene->getActors()[i];
                if (a->isDynamic()) check(a->isSleeping(), "PhysX body still active");
            }
        }
        auto m = measure([&] {
            steps(simulation, frames);
            return last->getGlobalPosition().z;
        });
        engine.sdk->releaseScene(*scene);
        return m;
    }, [&] {
        Area area;
        Shape floor;
        floor.extents = {half, half, .5f};
        floor.local.position.z = -.5f;
        area.actors.emplace_back().shapes.push_back(floor);
        World simulation(area);
        Shape box;
        box.extents = {.5f, .5f, .5f};
        box.group = 1;
        size_t last = 0;
        for (int i = 0; i < width * width; ++i) last = simulation.spawn(box, pos(i), {});
        simulation.configure(settings::maxStep, 1, false);
        if (asleep) {
            steps(simulation, 240);
            for (size_t i = 0; i <= last; ++i)
                check(simulation.state(i).asleep, "Box3D body still active");
        }
        return measure([&] {
            steps(simulation, frames);
            return simulation.state(last).position.z;
        });
    });
}
} // namespace

int main(int argc, char **argv)
{
    if (argc < 4 || argc > 6) {
        std::fprintf(stderr, "usage: dao_physics_bench inputs controls output.csv [routes|-] [even_trials]\n");
        return 2;
    }
    try {
        const int trials = argc == 6 ? std::stoi(argv[5]) : 10;
        check(trials >= 2 && trials <= 100 && trials % 2 == 0, "expected 2 to 100 even trials");
        const fs::path routes = argc >= 5 && std::string(argv[4]) != "-" ? argv[4] : "";
        std::vector<fs::path> scenes;
        for (const auto &file : fs::directory_iterator(argv[1])) {
            auto p = file.path();
            if (p.extension() == ".bin" && p.stem().string().rfind("area", 0) == 0) scenes.push_back(p);
        }
        std::sort(scenes.begin(), scenes.end());
        check(!scenes.empty(), "no static scenes");
        const auto version = b3GetVersion();
        std::printf("Box3D %d.%d.%d revision=%s double=%d simd=%d avx2_available=%d\n",
                    version.major, version.minor, version.revision, DAO_BOX_REVISION,
                    int(b3IsDoublePrecision()), DAO_BOX_SIMD, int(b3IsAVX2Available()));
        Engine engine;
        Log log(argv[3], trials);
        for (const auto &scene : scenes) {
            std::printf("comparing %s\n", scene.stem().string().c_str());
            std::fflush(stdout);
            compareArea(log, engine, scene, argv[2], routes);
        }
        for (int count : {8, 16})
            for (bool idle : {false, true}) compareBodies(log, engine, count, idle);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Benchmark failed. %s\n", e.what());
        return 1;
    }
}
