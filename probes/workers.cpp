// Repeated fixed-input comparison of the SDK's documented CPU worker option.
// This test does not load any third-party patches or change the game defaults.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "phys_common.h"
#include "Physics/StaticPhysicsStream.h"
#if NX_SDK_VERSION_NUMBER == 284
#include "Physics/LegacyCloth.h"
#endif
#include <NXU_helper.h>
#include <algorithm>
#include <chrono>

using namespace physics_test;
namespace
{
using File = std::unique_ptr<FILE, decltype(&fclose)>;
using Clock = std::chrono::steady_clock;

// The existing x86 reference build sets a two-bit affinity mask. Repeat
// trials on the first two available processors, without touching the game
// or any other process. Restrict the test before creating the SDK threads.
void CheckProcessors(bool limit)
{
    DWORD_PTR allowed = 0, system = 0;
    HANDLE self = GetCurrentProcess();
    check(GetProcessAffinityMask(self, &allowed, &system) && allowed, "Read process affinity");
    if (limit) {
        DWORD_PTR first = allowed & (0 - allowed);
        DWORD_PTR rest = allowed ^ first;
        check(rest != 0, "Two processors required for limited test");
        DWORD_PTR selected = first | (rest & (0 - rest));
        check(SetProcessAffinityMask(self, selected) &&
              GetProcessAffinityMask(self, &allowed, &system) && allowed == selected,
              "Set test process affinity");
    }
    printf("Test process affinity 0x%llx\n", static_cast<unsigned long long>(allowed));
}

std::vector<NxClothMesh *> Meshes(Engine &e, const char *file)
{
    File f(fopen(file, "rb"), fclose);
    check(bool(f), "Open mesh file");
    std::vector<NxClothMesh *> meshes;
    while (true) {
        char type[4];
        size_t got = fread(type, 1, 4, f.get());
        if (!got && feof(f.get())) break;
        NxU32 length = 0;
        check(got == 4 && fread(&length, 4, 1, f.get()) == 1 && length < 268435456, "Mesh header");
        if (std::memcmp(type, "CLTH", 4)) {
            check(fseek(f.get(), long(length), SEEK_CUR) == 0, "Skip other mesh");
            continue;
        }
        Stream bytes;
        bytes.data.resize(length);
        check(fread(bytes.data.data(), 1, length, f.get()) == length, "Read cloth");
#if NX_SDK_VERSION_NUMBER == 284
        Stream cooked;
        check(Physics::LegacyCloth::Cook(bytes.data.data(), length, cooked), "Cook legacy cloth");
        auto *mesh = e.sdk->createClothMesh(cooked);
#else
        auto *mesh = e.sdk->createClothMesh(bytes);
#endif
        check(mesh != nullptr, "Create cloth mesh");
        meshes.push_back(mesh);
    }
    check(meshes.size() >= 8 && meshes.size() < 4096, "Expected at least eight cloth records");
    return meshes;
}

struct Loaded : NXU_userNotify
{
    std::vector<NxTriangleMesh *> meshes;
    void NXU_notifyTriangleMesh(NxTriangleMesh *mesh, const char *) override { meshes.push_back(mesh); }
};

struct Level
{
    std::vector<unsigned char> data;
    unsigned actors;
    explicit Level(const char *file)
    {
        File f(fopen(file, "rb"), fclose);
        check(f && fseek(f.get(), 0, SEEK_END) == 0, "Open level");
        long length = ftell(f.get());
        check(length >= 16 && length < 268435456, "Level length");
        rewind(f.get());
        std::vector<unsigned char> raw(length);
        check(fread(raw.data(), 1, length, f.get()) == size_t(length), "Read level");
        Physics::StaticStream::Data source;
        check(Physics::StaticStream::Parse(raw.data(), raw.size(), source) &&
              Physics::StaticStream::Collection(source, NX_SDK_VERSION_NUMBER, data), "Level conversion");
        actors = source.actorCount;
    }

    void Populate(Engine &e, NxScene &scene, std::vector<NxActor *> &bodies, Loaded &loaded) const
    {
        auto copy = data;
        auto *collection = NXU::loadCollection("Static Physics", NXU::FT_BINARY, copy.data(), int(copy.size()));
        check(collection != nullptr, "Load level for timing");
        bool ok = NXU::instantiateCollection(collection, *e.sdk, &scene, nullptr, &loaded);
        NXU::releaseCollection(collection);
        NXU::releasePersistentMemory();
        check(ok && scene.getNbActors() == actors, "Level failed to instantiate");
        NxBounds3 bounds;
        bounds.setEmpty();
        for (unsigned i = 0; i < scene.getNbActors(); ++i) {
            auto *actor = scene.getActors()[i];
            for (unsigned j = 0; j < actor->getNbShapes(); ++j) {
                NxBounds3 b;
                actor->getShapes()[j]->getWorldBounds(b);
                bounds.combine(b);
            }
        }
        // Deterministic synthetic falling boxes over walkable and scenery
        // surfaces. There is no attempt to model a representative game FPS.
        for (unsigned i = 0; i < 4096 && bodies.size() < 128; ++i) {
            unsigned cell = (i * 1103 + 221) % 4096;
            const auto &low = bounds.min;
            auto span = bounds.max - low;
            NxVec3 start(low.x + span.x * ((cell % 64 + 0.5f) / 64),
                         low.y + span.y * ((cell / 64 + 0.5f) / 64), bounds.max.z + 1.f);
            NxRaycastHit hit;
            if (!scene.raycastClosestShape(NxRay(start, NxVec3(0,0,-1)), NX_STATIC_SHAPES, hit))
                continue;
            NxBoxShapeDesc shape;
            shape.dimensions = NxVec3(0.2f, 0.2f, 0.2f);
            NxActorDesc desc;
            NxBodyDesc body;
            desc.body = &body;
            desc.density = 1;
            desc.shapes.pushBack(&shape);
            desc.globalPose.t = hit.worldImpact + NxVec3(0,0,0.5f + 0.25f * (cell % 5));
            NxActor *actor = scene.createActor(desc);
            check(actor != nullptr, "Create benchmark box");
            bodies.push_back(actor);
        }
        check(bodies.size() == 128, "Insufficient ground for benchmark");
    }
};

struct Trial
{
    std::vector<float> state;
    std::vector<double> times;
    void Sample(const NxVec3 &v)
    {
        check(v.isFinite(), "Non-finite simulation result");
        state.push_back(v.x); state.push_back(v.y); state.push_back(v.z);
    }
};

void Measure(Engine &e, const std::vector<NxClothMesh *> &meshes, const Level *level,
             unsigned count, unsigned workers, unsigned frames, Trial &out)
{
    // PhysicsWorld::CreateScene, with only SDK threading changed between runs.
    NxSceneDesc desc;
    desc.gravity = NxVec3(0,0,-9.8f);
    desc.maxTimestep = 1.f / 30.f;
    desc.maxIter = 1;
    desc.flags = NX_SF_DISABLE_SCENE_MUTEX;
    desc.simType = NX_SIMULATION_SW;
    if (workers) {
        desc.flags |= NX_SF_ENABLE_MULTITHREAD;
        desc.internalThreadCount = workers;
    }
    auto *scene = e.sdk->createScene(desc);
    check(scene != nullptr, "Create worker scene");
    check(bool(scene->getFlags() & NX_SF_ENABLE_MULTITHREAD) == bool(workers), "Thread setting rejected");
    auto *material = scene->getMaterialFromIndex(0);
    material->setRestitution(0.5f);
    material->setStaticFriction(0.5f);
    material->setDynamicFriction(0.5f);
    std::vector<NxActor *> bodies;
    Loaded loaded;
    if (level)
        level->Populate(e, *scene, bodies, loaded);
    std::vector<NxCloth *> cloths;
    std::vector<std::vector<NxVec3>> output(count);
    std::vector<NxU32> sizes(count);
    size_t particles = 0;
    for (unsigned i = 0; i < count; ++i) {
        // Spread small workloads across the data set, retaining every
        // original record for the all-cloth case.
        auto *mesh = meshes[i * meshes.size() / count];
        NxClothMeshDesc data;
        check(mesh->saveToDesc(data), "Cloth mesh description");
        output[i].resize(data.numVertices);
        particles += data.numVertices;
        NxClothDesc d;
        d.clothMesh = mesh;
        d.flags = NX_CLF_GRAVITY | NX_CLF_DISABLE_COLLISION;
        d.meshData.verticesPosBegin = output[i].data();
        d.meshData.verticesPosByteStride = sizeof(NxVec3);
        d.meshData.numVerticesPtr = &sizes[i];
        d.meshData.maxVertices = data.numVertices;
        d.globalPose.t = NxVec3(float(i % 8) * 10.f, float(i / 8) * 10.f, 3);
        auto *cloth = scene->createCloth(d);
        check(cloth != nullptr, "Create worker test cloth");
        cloth->attachVertexToGlobalPosition(0, cloth->getPosition(0));
        cloths.push_back(cloth);
    }
    out.state.reserve(frames * (3 * particles + 9 * bodies.size()));
    out.times.reserve(frames);
    constexpr unsigned warmup = 12;
    for (unsigned step = 0; step < frames + warmup; ++step) {
        const auto start = Clock::now();
        scene->simulate(1.f / 30.f);
        scene->flushStream();
        bool ok = scene->fetchResults(NX_RIGID_BODY_FINISHED, true);
        const auto stop = Clock::now();
        check(ok, "Step worker scene");
        if (step < warmup) continue;
        out.times.push_back(std::chrono::duration<double, std::micro>(stop - start).count());
        // Per-step comparisons are outside the timed region.
        for (unsigned i = 0; i < count; ++i) {
            check(sizes[i] == output[i].size(), "Incomplete cloth buffer");
            for (const auto &v : output[i]) out.Sample(v);
        }
        for (const auto *body : bodies) {
            out.Sample(body->getGlobalPosition());
            out.Sample(body->getLinearVelocity());
            out.Sample(body->getAngularVelocity());
        }
    }
    for (auto *cloth : cloths)
        scene->releaseCloth(*cloth);
    e.sdk->releaseScene(*scene);
    for (auto *mesh : loaded.meshes)
        e.sdk->releaseTriangleMesh(*mesh);
    check(!e.sdk->getNbTriangleMeshes(), "Unreleased triangle mesh");
}

void Benchmark(Engine &engine, const std::vector<NxClothMesh *> &meshes, const Level &level,
               unsigned frames, unsigned rounds, FILE *f)
{
    fprintf(f, "case,round,workers,cloths,static_actors,boxes,steps,median_us,p95_us,mean_us,scalar_samples,changed,max_abs_delta\n");
    for (unsigned workload : {0u, 1u, 2u, 3u}) {
        unsigned count = workload == 0 ? 1 : workload == 2 ? unsigned(meshes.size()) : 8;
        bool mixed = workload == 3;
        auto name = mixed ? "mixed" : workload == 0 ? "one" : workload == 1 ? "eight" : "all";
        std::vector<float> reference;
        for (unsigned round = 0; round < rounds; ++round) {
            for (unsigned variant = 0; variant < 5; ++variant) {
                const unsigned workers = (variant + round) % 5;
                Trial trial;
                Measure(engine, meshes, mixed ? &level : nullptr, count, workers, frames, trial);
                if (reference.empty()) reference = trial.state;
                check(reference.size() == trial.state.size(), "Changed state size");
                size_t changes = 0;
                double maxError = 0;
                for (size_t i = 0; i < reference.size(); ++i) {
                    const double delta = std::abs(double(reference[i]) - trial.state[i]);
                    if (delta != 0) ++changes;
                    maxError = (std::max)(maxError, delta);
                }
                double total = 0;
                for (double t : trial.times) total += t;
                std::sort(trial.times.begin(), trial.times.end());
                fprintf(f, "%s,%u,%u,%u,%u,%u,%u,%.3f,%.3f,%.3f,%zu,%zu,%.9g\n",
                        name, round, workers, count, mixed ? level.actors : 0, mixed ? 128 : 0,
                        frames, trial.times[frames/2], trial.times[frames*95/100],
                        total/frames, reference.size(), changes, maxError);
                fflush(f);
            }
        }
        printf("Completed %s\n", name);
    }
}
} // namespace

int main(int argc, char **argv)
{
    if (argc != 6 && (argc != 7 || std::strcmp(argv[6], "--two-cpus"))) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    try {
        CheckProcessors(argc == 7);
        Engine engine;
        const unsigned frames = unsigned(std::atoi(argv[4])), rounds = unsigned(std::atoi(argv[5]));
        check(frames >= 10 && frames <= 600 && rounds >= 1 && rounds <= 20, "Trial parameters");
        auto meshes = Meshes(engine, argv[1]);
        Level level(argv[2]);
        File out(fopen(argv[3], "wb"), fclose);
        check(bool(out), "Worker output");
        Benchmark(engine, meshes, level, frames, rounds, out.get());
        for (auto *m : meshes) engine.sdk->releaseClothMesh(*m);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Worker test failed. %s\n", e.what());
        return 1;
    }
}
