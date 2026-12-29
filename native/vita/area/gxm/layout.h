#pragma once

#include "../renderer.h"
#include <cstddef>
#include <cstdint>

namespace dao::vita::gxm {
// Device-independent parts of the upload path. These also run in the host tests.
constexpr unsigned width = 960, height = 544, maxRects = 4096;
constexpr unsigned indexLimit = 64000; // SCE_GXM_INDEX_SOURCE_INDEX_16BIT
constexpr std::size_t maxIndexBatch = 63996; // whole triangles, next chunk word aligned

std::size_t textureBytes(const Texture &texture);
void swizzle(const Texture &texture, const std::uint8_t *source, std::uint8_t *destination);

// The shaders expect rows of a matrix acting on a column position.
// GXM's conventional viewport faces up, with clip depth in [-w, w].
gfx::Matrix projection(const gfx::Matrix &clip);
gfx::Matrix pixels();

// The second vertex stream combines lighting, vertex colors and instance tint.
void illuminate(const Header &, const float *model, const Vertex *vertices,
                const Mesh &, std::uint32_t tint, std::uint32_t *colors);
} // namespace dao::vita::gxm
