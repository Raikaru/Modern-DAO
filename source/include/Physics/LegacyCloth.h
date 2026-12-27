#pragma once

// The game's NXS CLTH v3 meshes predate the hierarchical cloth solver.
// Read only the documented-by-data geometry prefix and let the installed
// cooker rebuild its solver tables. Never hand a v3 stream to the 2.8.4 reader.
#include <NxPhysics.h>
#include <NxCooking.h>
#include "Physics/MemoryStreamAdapters.h"
#include <cmath>
#include <cstring>
#include <vector>

namespace Physics
{
namespace LegacyCloth
{
inline unsigned Word(const unsigned char *bytes)
{
    unsigned value;
    std::memcpy(&value, bytes, 4);
    return value;
}

inline bool IsVersion3(const unsigned char *src, size_t bytes)
{
    return src && bytes >= 12 && std::memcmp(src, "NXS\001CLTH", 8) == 0 && Word(src + 8) == 3;
}

inline bool Cook(const unsigned char *src, size_t bytes, NxStream &output)
{
    static_assert(sizeof(NxReal) == 4 && sizeof(NxU32) == 4 && sizeof(NxVec3) == 12);
    // Only the little-endian, unweighted, unflagged format verified against
    // the original Win32 SDK is supported. Other formats need their own reader.
    if (!IsVersion3(src, bytes) || bytes < 32 || Word(src + 12) != 1 || Word(src + 16) != 0)
        return false;
    NxClothMeshDesc desc;
    std::memcpy(&desc.weldingDistance, src + 20, 4);
    if (!std::isfinite(desc.weldingDistance) || desc.weldingDistance < 0)
        return false;

    desc.numVertices = Word(src + 24);
    if (desc.numVertices < 3 || desc.numVertices > (bytes - 32) / 12)
        return false;
    const size_t triangleOffset = 32 + size_t(desc.numVertices) * 12;
    desc.numTriangles = Word(src + triangleOffset - 4);
    if (!desc.numTriangles || desc.numTriangles > (bytes - triangleOffset) / 12)
        return false;

    std::vector<NxVec3> vertices(desc.numVertices);
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        float xyz[3];
        std::memcpy(xyz, src + 28 + 12 * i, 12);
        if (!std::isfinite(xyz[0]) || !std::isfinite(xyz[1]) || !std::isfinite(xyz[2]))
            return false;
        vertices[i].set(xyz[0], xyz[1], xyz[2]);
    }
    std::vector<NxU32> indices(size_t(desc.numTriangles) * 3);
    std::memcpy(indices.data(), src + triangleOffset, 4 * indices.size());
    for (NxU32 index : indices)
        if (index >= desc.numVertices)
            return false;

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
