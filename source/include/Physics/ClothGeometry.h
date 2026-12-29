#pragma once

#include <cmath>
#include <cstddef>
#include <cstring>

// DAO's PC NXS CLTH v3 records start with the original indexed triangle
// mesh. The following solver tables are private to the old cooker. Neither
// the portable solver nor the 2.8.4 recook path needs to interpret them.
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

struct Geometry
{
    unsigned vertices, triangles;
    float weldingDistance;
    const unsigned char *points;
    const unsigned char *indices;
};

// Validate before allocating or indexing. The verified PC records contain
// neither per-vertex masses nor tear flags, and use 32-bit triangle indices.
inline bool ReadGeometry(const unsigned char *src, size_t bytes, Geometry &out)
{
    static_assert(sizeof(float) == 4 && sizeof(unsigned) == 4);
    if (!src || bytes < 32 || Word(src + 12) != 1 || Word(src + 16) != 0)
        return false;
    float weld;
    std::memcpy(&weld, src + 20, 4);
    if (!std::isfinite(weld) || weld < 0)
        return false;
    const unsigned vertices = Word(src + 24);
    if (vertices < 3 || vertices > (bytes - 32) / 12)
        return false;
    const size_t triangleOffset = 32 + size_t(vertices) * 12;
    const unsigned triangles = Word(src + triangleOffset - 4);
    if (!triangles || triangles > (bytes - triangleOffset) / 12)
        return false;
    const unsigned char *points = src + 28;
    const unsigned char *indices = src + triangleOffset;
    for (size_t i = 0; i < vertices; ++i)
    {
        float xyz[3];
        std::memcpy(xyz, points + 12 * i, 12);
        if (!std::isfinite(xyz[0]) || !std::isfinite(xyz[1]) || !std::isfinite(xyz[2]))
            return false;
    }
    for (size_t i = 0; i < size_t(triangles) * 3; ++i)
        if (Word(indices + 4 * i) >= vertices)
            return false;
    out = {vertices, triangles, weld, points, indices};
    return true;
}
} // namespace LegacyCloth
} // namespace Physics
