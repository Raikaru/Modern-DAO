#pragma once

#include "../format.h"

#include <cstddef>

namespace dao::vita::texture_cache {
struct Level {
    unsigned columns, rows, bytes;
    unsigned size() const { return columns * rows * bytes; }
};

Level level(unsigned w, unsigned h, unsigned format);
std::size_t textureBytes(const Texture &texture);
void swizzle(const Texture &, const std::uint8_t *source, std::uint8_t *destination);

// Drop the highest-resolution level from a validated DAV source span.
Texture smaller(Texture texture);
// A strip covers 'rows' complete rows of pixels or blocks. The count must
// be a power of two and firstRow must be a multiple of it.
void swizzleRows(Level, unsigned firstRow, unsigned rows, const std::uint8_t *source,
                 std::uint8_t *destination);
} // namespace dao::vita::texture_cache
