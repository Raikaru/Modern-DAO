#include "layout.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace dao::vita::texture_cache {
namespace {
bool validDimension(unsigned side)
{
    return side && side <= 4096 && !(side & (side - 1));
}

// Write linearly into GPU memory. Within each square, the low Morton
// bit advances down a row and the next bit advances to the right.
// A BC element is one entire DDS block, retaining its internal selectors.
template<unsigned Bytes>
void square(const std::uint8_t *src, unsigned stride, unsigned side, std::uint8_t *&dst)
{
    if (side == 1) {
        std::memcpy(dst, src, Bytes);
        dst += Bytes;
        return;
    }
    const auto half = side / 2;
    const auto down = half * stride, right = half * Bytes;
    if (half == 1) {
        std::memcpy(dst, src, Bytes);
        std::memcpy(dst + Bytes, src + down, Bytes);
        std::memcpy(dst + Bytes * 2, src + right, Bytes);
        std::memcpy(dst + Bytes * 3, src + down + right, Bytes);
        dst += Bytes * 4;
        return;
    }
    square<Bytes>(src, stride, half, dst);
    square<Bytes>(src + down, stride, half, dst);
    square<Bytes>(src + right, stride, half, dst);
    square<Bytes>(src + down + right, stride, half, dst);
}

unsigned spread(unsigned x)
{
    // Leave a zero between each pair of bits. The largest coordinate
    // is 4095, so four splitting steps produce all the needed bits.
    x = (x | (x << 8)) & 0x00ff00ff;
    x = (x | (x << 4)) & 0x0f0f0f0f;
    x = (x | (x << 2)) & 0x33333333;
    return (x | (x << 1)) & 0x55555555;
}
} // namespace

Level level(unsigned w, unsigned h, unsigned format)
{
    if (format == rgba8) return {w, h, 4};
    return {(w + 3) / 4, (h + 3) / 4, format == bc1 ? 8u : 16u};
}

std::size_t textureBytes(const Texture &t)
{
    if (!validDimension(t.width) || !validDimension(t.height) || !t.levels ||
        (t.format != rgba8 && t.format != bc1 && t.format != bc3))
        throw std::runtime_error("GXM needs power-of-two RGBA8, BC1 or BC3 textures up to 4096");
    unsigned w = t.width, h = t.height;
    std::size_t bytes = 0;
    for (unsigned i = 0; i < t.levels; ++i) {
        bytes += level(w, h, t.format).size();
        if (w == 1 && h == 1 && i + 1 != t.levels)
            throw std::runtime_error("Too many texture mip levels");
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    if (bytes != t.bytes) throw std::runtime_error("Unexpected texture payload length");
    return bytes;
}

void swizzle(const Texture &t, const std::uint8_t *src, std::uint8_t *dst)
{
    textureBytes(t);
    unsigned w = t.width, h = t.height;
    for (unsigned i = 0; i < t.levels; ++i) {
        const auto l = level(w, h, t.format);
        const auto side = std::min(l.columns, l.rows);
        const auto stride = l.columns * l.bytes;
        for (unsigned y = 0; y < l.rows; y += side) {
            for (unsigned x = 0; x < l.columns; x += side) {
                const auto *origin = src + y * stride + x * l.bytes;
                if (l.bytes == 4) square<4>(origin, stride, side, dst);
                else if (l.bytes == 8) square<8>(origin, stride, side, dst);
                else square<16>(origin, stride, side, dst);
            }
        }
        src += l.size();
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
}

Texture smaller(Texture t)
{
    const auto bytes = level(t.width, t.height, t.format).size();
    t.bytes -= bytes;
    t.offset += bytes;
    t.width = std::max(1u, t.width / 2);
    t.height = std::max(1u, t.height / 2);
    --t.levels;
    return t;
}

void swizzleRows(Level l, unsigned firstRow, unsigned rows, const std::uint8_t *src, std::uint8_t *dst)
{
    const unsigned stride = l.columns * l.bytes;
    const unsigned side = std::min(l.columns, rows);
    const unsigned tile = std::min(l.columns, l.rows);
    for (unsigned y = firstRow; y < firstRow + rows; y += side) {
        for (unsigned x = 0; x < l.columns; x += side) {
            const auto base = (x / tile + y / tile) * tile * tile;
            const auto offset = base + spread(y % tile) + 2 * spread(x % tile);
            auto *target = dst + offset * l.bytes;
            const auto *origin = src + (y - firstRow) * stride + x * l.bytes;
            if (l.bytes == 4) square<4>(origin, stride, side, target);
            else if (l.bytes == 8) square<8>(origin, stride, side, target);
            else square<16>(origin, stride, side, target);
        }
    }
}
} // namespace dao::vita::texture_cache
