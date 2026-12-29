#pragma once

#include "../renderer.h"
#include "../texture_cache/layout.h"
#include <cstddef>
#include <cstdint>

namespace dao::vita::gxm {
// Device-independent parts of the upload path. These also run in the host tests.
constexpr unsigned width = 960, height = 544, maxRects = 4096;
constexpr unsigned indexLimit = 64000; // SCE_GXM_INDEX_SOURCE_INDEX_16BIT
constexpr std::size_t maxIndexBatch = 63996; // whole triangles, next chunk word aligned

using texture_cache::textureBytes;
using texture_cache::swizzle;

// The DAV vertex keeps normals and source color for lighting. GXM only
// consumes XYZ and the original pair of half-float texture coordinates.
struct TexturedVertex {
    float x, y, z;
    std::uint16_t u, v;
};
struct LightInput {
    std::uint32_t rgba;
    std::int8_t nx, ny, nz, nw;
};
static_assert(sizeof(TexturedVertex) == 16 && offsetof(TexturedVertex,u) == 12);
static_assert(sizeof(LightInput) == 8);

void packVertices(TexturedVertex *dst, const Vertex *src, unsigned count);

// The shaders expect rows of a matrix acting on a column position.
// GXM's conventional viewport faces up, with clip depth in [-w, w].
gfx::Matrix projection(const gfx::Matrix &clip);
gfx::Matrix pixels();

// The second vertex stream combines lighting, vertex colors and instance tint.
void illuminate(const Header &, const float *model, const Vertex *vertices,
                const Mesh &, std::uint32_t tint, std::uint32_t *colors);
void relight(const Header &, const float *model, const LightInput *vertices,
             const Mesh &, std::uint32_t tint, std::uint32_t *colors);
} // namespace dao::vita::gxm
