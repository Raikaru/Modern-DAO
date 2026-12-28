// Run a controlled cloth simulation using legacy game meshes, reconstructed
// stream classes and the engine conversion from MeshFootprint to NxMeshData.
#include "phys_common.h"
#include "Physics/MemoryStream.h"
#include "Physics/MemoryStreamAdapters.h"
#include "Physics/MeshFootprint.h"
#if NX_SDK_VERSION_NUMBER == 283 || NX_SDK_VERSION_NUMBER == 284 || defined(DAO_RECOOK_CONTROL)
#include "Physics/LegacyCloth.h"
#endif

namespace Physics {
#include "cloth_output.inl"
}
using namespace physics_test;

static void Test(Engine &e, NxScene &scene, unsigned index, const std::vector<NxU8> &data, FILE *report)
{
    Physics::MemoryStream stored;
    stored.storeBuffer(data.data(), unsigned(data.size()));
    auto input = stored.MakeReadStream();
#if NX_SDK_VERSION_NUMBER == 283 || NX_SDK_VERSION_NUMBER == 284 || defined(DAO_RECOOK_CONTROL)
    auto *mesh = Physics::LegacyCloth::Load(*e.sdk, input);
#else
    auto *mesh = e.sdk->createClothMesh(input);
#endif
    check(mesh != nullptr, "Load cloth mesh");
    NxClothMeshDesc descriptor;
    check(mesh->saveToDesc(descriptor) && descriptor.numVertices > 1, "Cloth descriptor");
    const unsigned count = descriptor.numVertices;
    std::vector<NxVec3> positions(count), normals(count), start(count), finalPositions(count);
    std::vector<NxU32> indices(descriptor.numTriangles * 3);
    unsigned nv = 0, ni = 0;
    Physics::MeshFootprint storage;
    storage.verticesPosBegin = positions.data();
    storage.verticesNormalBegin = normals.data();
    storage.verticesPosByteStride = storage.verticesNormalByteStride = sizeof(NxVec3);
    storage.numVerticesPtr = &nv;
    storage.maxVertices = count;
    storage.indicesBegin = indices.data();
    storage.indicesByteStride = sizeof(NxU32);
    storage.maxIndices = unsigned(indices.size());
    storage.numIndicesPtr = &ni;

    NxClothDesc desc;
    desc.clothMesh = mesh;
    desc.flags = NX_CLF_GRAVITY | NX_CLF_DISABLE_COLLISION;
    desc.meshData = Physics::CopyNamedDesc(&storage);
    check(desc.isValid(), "Cloth actor descriptor");
    auto *cloth = scene.createCloth(desc);
    check(cloth && cloth->getNumberOfParticles() == count, "Cloth creation");
    cloth->getPositions(start.data());
    cloth->attachVertexToGlobalPosition(0, start[0]);
    float maxMotion = 0, maxAnchorDrift = 0, maxOutputDelta = 0;
    constexpr unsigned frames = 60;
    for (unsigned frame = 0; frame < frames; ++frame) {
        scene.simulate(1.f / 60.f);
        scene.flushStream();
        check(scene.fetchResults(NX_RIGID_BODY_FINISHED, true), "Cloth simulation");
        cloth->getPositions(finalPositions.data());
        check(nv == count && ni == indices.size(), "Mesh output counts");
        for (unsigned i = 0; i < count; ++i) {
            check(finalPositions[i].isFinite() && positions[i].isFinite() && normals[i].isFinite(),
                  "Non-finite solver output");
            const float motion = (finalPositions[i] - start[i]).magnitude();
            if (i == 0) maxAnchorDrift = (std::max)(maxAnchorDrift, motion);
            else maxMotion = (std::max)(maxMotion, motion);
            maxOutputDelta = (std::max)(maxOutputDelta, (positions[i] - finalPositions[i]).magnitude());
        }
        for (auto j : indices) check(j < nv, "Output index outside cloth vertex buffer");
    }
    fprintf(report, "%u,%u,%u,%u,%.9g,%.9g,%.9g\n", index, nv, ni, frames,
            maxMotion, maxAnchorDrift, maxOutputDelta);
    check(maxAnchorDrift < 0.01f && maxMotion > 0.00001f, "Cloth motion or anchor");
    check(maxOutputDelta < 0.001f, "Mismatch between solver and mesh positions");
    scene.releaseCloth(*cloth);
    e.sdk->releaseClothMesh(*mesh);
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    unsigned index = 0, cloths = 0;
    try {
        Engine e;
        NxSceneDesc sceneDesc;
        sceneDesc.gravity = NxVec3(0,0,-9.81f);
        sceneDesc.simType = NX_SIMULATION_SW;
        auto *scene = e.sdk->createScene(sceneDesc);
        check(scene != nullptr, "Cloth scene");
        using File = std::unique_ptr<FILE, decltype(&fclose)>;
        File input(fopen(argv[1], "rb"), fclose), report(fopen(argv[2], "wb"), fclose);
        check(input && report, "Open cloth test files");
        fprintf(report.get(), "id,vertices,indices,steps,max_motion,anchor_drift,buffer_delta\n");
        while (true) {
            char type[4];
            auto n = fread(type, 1, 4, input.get());
            if (n == 0 && feof(input.get())) break;
            unsigned len;
            check(n == 4 && fread(&len, sizeof(len), 1, input.get()) == 1 &&
                  len > 12 && len < 256u*1024*1024, "Cloth record length");
            std::vector<NxU8> raw(len);
            check(fread(raw.data(), 1, len, input.get()) == len, "Cloth record");
            if (!memcmp(type, "CLTH", 4)) {
                Test(e, *scene, index, raw, report.get());
                ++cloths;
            }
            ++index;
        }
        e.sdk->releaseScene(*scene);
        printf("Simulated %u cloths for %u steps, %u SDK messages\n", cloths, cloths*60, e.diagnostics.messages);
        return cloths ? 0 : 1;
    } catch (const std::exception &e) {
        fprintf(stderr, "Cloth test failed at %u. %s\n", index, e.what());
        return 1;
    }
}
