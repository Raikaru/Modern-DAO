#pragma once

// The game's NXS CLTH v3 meshes predate the hierarchical cloth solver.
// Read only the documented-by-data geometry prefix and let the installed
// cooker rebuild its solver tables. Never hand a v3 stream to the 2.8.4 reader.
#include <NxPhysics.h>
#include <NxCooking.h>
#include "Physics/MemoryStreamAdapters.h"
#include "Physics/ClothGeometry.h"
#include <cstring>
#include <vector>

namespace Physics
{
namespace LegacyCloth
{
inline bool Cook(const unsigned char *src, size_t bytes, NxStream &output)
{
    static_assert(sizeof(NxReal) == 4 && sizeof(NxU32) == 4 && sizeof(NxVec3) == 12);
    Geometry geometry;
    if (!IsVersion3(src, bytes) || !ReadGeometry(src, bytes, geometry))
        return false;
    NxClothMeshDesc desc;
    desc.weldingDistance = geometry.weldingDistance;
    desc.numVertices = geometry.vertices;
    desc.numTriangles = geometry.triangles;
    std::vector<NxVec3> vertices(geometry.vertices);
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        float xyz[3];
        std::memcpy(xyz, geometry.points + 12 * i, 12);
        vertices[i].set(xyz[0], xyz[1], xyz[2]);
    }
    std::vector<NxU32> indices(size_t(geometry.triangles) * 3);
    std::memcpy(indices.data(), geometry.indices, 4 * indices.size());

    desc.points = vertices.data();
    desc.triangles = indices.data();
    desc.pointStrideBytes = sizeof(NxVec3);
    desc.triangleStrideBytes = 3 * sizeof(NxU32);
    return desc.isValid() && NxCookClothMesh(desc, output);
}

// Use the same stream classes in the engine and the integration test. The
// original stream remains owned by the cloth prototype throughout the call.
inline NxClothMesh *Load(NxPhysicsSDK &sdk, MemoryReadStream &input)
{
    if (!input.data || input.length < 12 || std::memcmp(input.data, "NXS\001CLTH", 8))
        return nullptr;
    if (!IsVersion3(input.data, input.length))
        return sdk.createClothMesh(input);
    MemoryWriteStream cooked;
    if (!Cook(input.data, input.length, cooked))
        return nullptr;
    MemoryReadStream converted(cooked.buffer, cooked.length);
    return sdk.createClothMesh(converted);
}
} // namespace LegacyCloth
} // namespace Physics
