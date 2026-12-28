#include "phys_common.h"
#ifdef DAO_GAME_STREAMS
#include "Physics/MemoryStreamAdapters.h"
#include "Physics/MemoryStream.h"
#endif
#if NX_SDK_VERSION_NUMBER == 283 || NX_SDK_VERSION_NUMBER == 284
#include "../source/include/Physics/LegacyCloth.h"
#endif
using namespace physics_test;

#ifndef DAO_GAME_STREAMS
static bool inspect(NxPhysicsSDK &sdk, const char *type, Stream &in, Geometry &out)
{
    if (std::strcmp(type, "MESH") == 0) {
        auto *mesh = sdk.createTriangleMesh(in);
        if (!mesh) return false;
        NxTriangleMeshDesc d;
        check(mesh->saveToDesc(d), "triangle mesh description");
        out.verify(d, (d.flags & NX_MF_16_BIT_INDICES) != 0);
        sdk.releaseTriangleMesh(*mesh);
    } else if (std::strcmp(type, "CLTH") == 0) {
#if NX_SDK_VERSION_NUMBER == 283 || NX_SDK_VERSION_NUMBER == 284
        Stream cooked;
        check(Physics::LegacyCloth::Cook(in.data.data(), in.data.size(), cooked), "legacy cloth conversion");
        auto *mesh = sdk.createClothMesh(cooked);
        check(cooked.pos == cooked.data.size(), "cloth reader did not consume its stream");
#else
        auto *mesh = sdk.createClothMesh(in);
#endif
        if (!mesh) return false;
        NxClothMeshDesc d;
        check(mesh->saveToDesc(d), "cloth description");
        out.verify(d, (d.flags & NX_MF_16_BIT_INDICES) != 0);
        sdk.releaseClothMesh(*mesh);
    } else if (std::strcmp(type, "CVXM") == 0) {
        auto *mesh = sdk.createConvexMesh(in);
        if (!mesh) return false;
        NxConvexMeshDesc d;
        check(mesh->saveToDesc(d), "convex mesh description");
        out.verify(d, (d.flags & NX_CF_16_BIT_INDICES) != 0);
        sdk.releaseConvexMesh(*mesh);
    } else throw std::runtime_error("unknown mesh type");
    return true;
}

#else
static bool inspectGame(NxPhysicsSDK &sdk, const char *type, Stream &in, Geometry &out)
{
    Physics::MemoryStream owner;
    // Let the reconstructed stream perform its own allocation and growth.
    owner.storeBuffer(in.data.data(), 8);
    owner.storeBuffer(in.data.data() + 8, NxU32(in.data.size() - 8));
    auto input = owner.MakeReadStream();
    check(input.length == in.data.size() && !memcmp(input.data, in.data.data(), input.length),
          "game stream allocation");
    if (!strcmp(type, "MESH")) {
        auto *mesh = sdk.createTriangleMesh(input);
        if (!mesh) return false;
        NxTriangleMeshDesc desc;
        check(mesh->saveToDesc(desc), "game triangle descriptor");
        out.verify(desc, (desc.flags & NX_MF_16_BIT_INDICES) != 0);
        sdk.releaseTriangleMesh(*mesh);
    } else if (!strcmp(type, "CLTH")) {
#if NX_SDK_VERSION_NUMBER == 283 || NX_SDK_VERSION_NUMBER == 284
        auto *mesh = Physics::LegacyCloth::Load(sdk, input);
#else
        auto *mesh = sdk.createClothMesh(input);
#endif
        if (!mesh) return false;
        NxClothMeshDesc desc;
        check(mesh->saveToDesc(desc), "game cloth descriptor");
        out.verify(desc, (desc.flags & NX_MF_16_BIT_INDICES) != 0);
        sdk.releaseClothMesh(*mesh);
    } else if (!strcmp(type, "CVXM")) {
        auto *mesh = sdk.createConvexMesh(input);
        if (!mesh) return false;
        NxConvexMeshDesc desc;
        check(mesh->saveToDesc(desc), "game convex descriptor");
        out.verify(desc, (desc.flags & NX_CF_16_BIT_INDICES) != 0);
        sdk.releaseConvexMesh(*mesh);
    } else throw std::runtime_error("unknown mesh type");
    in.pos = size_t(input.cursor - input.data);
    return true;
}
#endif

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    try {
        Engine engine;
        using File = std::unique_ptr<FILE, decltype(&fclose)>;
        File input(fopen(argv[1], "rb"), fclose);
        File report(fopen(argv[2], "wb"), fclose);
        check(input && report, "open test inputs");
        fprintf(report.get(), "id,type,bytes,read,vertices,triangles,vertex_fingerprint,index_fingerprint\n");
        unsigned count = 0, failed = 0;
        unsigned long long vertices = 0, triangles = 0;
        for (;;) {
            char tag[5]{};
            size_t got = fread(tag, 1, 4, input.get());
            if (!got && feof(input.get())) break;
            NxU32 len = 0;
            check(got == 4 && fread(&len, 4, 1, input.get()) == 1, "mesh header");
            check(len >= 12 && len < 256u*1024*1024, "mesh length");
            Stream buffer;
            buffer.data.resize(len);
            check(fread(buffer.data.data(), 1, len, input.get()) == len, "mesh payload");
            check(!memcmp(buffer.data.data(), "NXS", 3) && !memcmp(buffer.data.data()+4, tag, 4), "mesh tag");
            Geometry g;
#ifdef DAO_GAME_STREAMS
            if (!inspectGame(*engine.sdk, tag, buffer, g)) ++failed;
#else
            if (!inspect(*engine.sdk, tag, buffer, g)) ++failed;
#endif
            fprintf(report.get(), "%u,%s,%u,%zu,%u,%u,%016llx,%016llx\n", count, tag, len,
                    buffer.pos, g.vertices, g.triangles, static_cast<unsigned long long>(g.points),
                    static_cast<unsigned long long>(g.topology));
            vertices += g.vertices;
            triangles += g.triangles;
            ++count;
        }
        printf("Streams %u failed %u vertices %llu triangles %llu SDK messages %u\n",
               count, failed, vertices, triangles, engine.diagnostics.messages);
        return count && !failed ? 0 : 1;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Mesh check failed. %s\n", e.what());
        return 1;
    }
}
