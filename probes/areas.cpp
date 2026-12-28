#include "area_observer.h"
#include <algorithm>
using namespace physics_test;

#ifdef DAO_MOTION_CONTROL
void writeMotionControl(NxScene &scene, const char *rayFile, const char *areaFile);
#endif

int main(int argc, char **argv)
{
    if (argc < 2 || argc > 4) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    try {
        std::unique_ptr<FILE, decltype(&fclose)> f(fopen(argv[1], "rb"), fclose);
        check(f && fseek(f.get(), 0, SEEK_END) == 0, "area input");
        long len = ftell(f.get());
        check(len > 0 && len <= 268435456, "area length");
        rewind(f.get());
        std::vector<unsigned char> file(len);
        check(fread(file.data(), 1, len, f.get()) == size_t(len), "area read");
        Format::Data data;
        check(Format::Parse(file.data(), file.size(), data), "area envelope");
        std::vector<unsigned char> nxu;
        check(Format::Collection(data, NX_SDK_VERSION_NUMBER, nxu), "area format");
        Engine e;
        Observer observer;
        observer.decode(data);
        void *envelope = nullptr;
        int size = 0;
        check(Format::Serialize(nxu.data(), nxu.size(), observer.actorData, data.actorCount,
                                observer.shapeData, data.shapeCount, &envelope, &size), "serialize");
        Format::Data written;
        std::vector<unsigned char> duplicate;
        check(Format::Parse(envelope, size, written) &&
              Format::Collection(written, NX_SDK_VERSION_NUMBER, duplicate) && duplicate == nxu,
              "scene round trip");
        check(!Format::Parse(envelope, size - 1, written), "truncation rejected");
        ::operator delete(envelope);
        printf("source %u actors %u shapes %u\n", Format::Read(data.collection+11), data.actorCount, data.shapeCount);
        NXU::setErrorReport(&observer);
        auto *collection = NXU::loadCollection("Static Physics", NXU::FT_BINARY, nxu.data(), int(nxu.size()));
        check(collection != nullptr, "scene load");
        NxSceneDesc sd;
        sd.gravity = NxVec3(0, 0, -9.81f);
        sd.simType = NX_SIMULATION_SW;
        auto *scene = e.sdk->createScene(sd);
        check(scene != nullptr, "create scene");
        bool loaded = NXU::instantiateCollection(collection, *e.sdk, scene, nullptr, &observer);
        // Exercise NxuStream2's own writer too, independently of DAO's envelope.
#if NX_SDK_VERSION_NUMBER == 283 || NX_SDK_VERSION_NUMBER == 284
        size_t writtenSize = 0;
#else
        int writtenSize = 0;
#endif
        void *saved = NXU::saveCollectionToMemory(collection, "Physics", NXU::FT_BINARY,
                                                  false, false, nullptr, 0, writtenSize);
        check(saved && writtenSize, "SDK serialisation");
        Format::Data savedData = data;
        savedData.collection = (const unsigned char *)saved;
        savedData.collectionSize = unsigned(writtenSize);
        bool readable = Format::Collection(savedData, NX_SDK_VERSION_NUMBER, duplicate);
        printf("SDK writer bytes %zu readable %d\n", size_t(writtenSize), readable);
        check(readable, "SDK writer output reconversion");
        NXU::releaseCollectionMemory(saved);
        NXU::releaseCollection(collection);
        NXU::releasePersistentMemory();
        NXU::setErrorReport(nullptr);
        printf("instantiated %d, actors %u shapes %u records %u/%u meshes %u out-of-order %u failures %u\n",
               int(loaded), observer.actors, observer.shapes, observer.actorRecords, observer.shapeRecords,
               observer.meshes, observer.links, observer.failures);
        check(loaded && scene->getNbActors() == observer.actors && observer.actorRecords == data.actorCount &&
              observer.shapeRecords == data.shapeCount && !observer.links && !observer.failures, "area instance counts");
        scene->simulate(1.0f/60.0f);
        scene->flushStream();
        check(scene->fetchResults(NX_RIGID_BODY_FINISHED, true), "area simulation");
        NxVec3 lo = observer.box.min, hi = observer.box.max;
        check(lo.isFinite() && hi.isFinite() && lo.x < hi.x && lo.y < hi.y, "scene bounds");
        std::unique_ptr<FILE, decltype(&fclose)> samples(argc >= 3 ? fopen(argv[2], "wb") : nullptr, fclose);
        std::unique_ptr<FILE, decltype(&fclose)> origins(argc == 4 ? fopen(argv[3], "rb") : nullptr, fclose);
        if (argc == 4) {
            char line[200];
            check(origins && fgets(line, sizeof(line), origins.get()), "reference ray headers");
        }
        if (argc >= 3) {
            check(!!samples, "ray sample output");
            fputs("x,y,z,hit,distance,type\n", samples.get());
        }
        unsigned hits = 0;
        uint64_t mask = 14695981039346656037ull;
        for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
            float a = lo.x + (hi.x - lo.x) * ((x+0.5f) / 32.0f);
            float b = lo.y + (hi.y - lo.y) * ((y+0.5f) / 32.0f);
            float z = hi.z + 1.f;
            if (origins) {
                char line[200];
                check(fgets(line, sizeof(line), origins.get()) &&
                      sscanf(line, "%f,%f,%f,", &a, &b, &z) == 3 &&
                      std::isfinite(a) && std::isfinite(b) && std::isfinite(z), "reference ray input");
            }
            NxRay ray(NxVec3(a,b,z), NxVec3(0,0,-1));
            NxRaycastHit hit;
            NxShape *picked=scene->raycastClosestShape(ray, NX_ALL_SHAPES, hit);
            Geometry::add(mask, picked ? 1 : 0);
            hits += picked != nullptr;
            if (picked)
                check(std::isfinite(hit.distance) && hit.distance >= 0, "ray hit distance");
            if (samples)
                fprintf(samples.get(), "%.9g,%.9g,%.9g,%d,%.9g,%d\n",
                        a, b, z, int(!!picked), picked ? hit.distance : 0.f,
                        picked ? int(picked->getType()) : -1);
        }
        printf("ray hits %u / 1024 mask %016llx SDK messages %u NXU warnings %u\n", hits, static_cast<unsigned long long>(mask), e.diagnostics.messages, observer.warnings);
#ifdef DAO_MOTION_CONTROL
        if (samples) {
            samples.reset();
            writeMotionControl(*scene, argv[2], argv[1]);
        }
#endif
        e.sdk->releaseScene(*scene);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Area test failed. %s\n", e.what());
        return 1;
    }
}
