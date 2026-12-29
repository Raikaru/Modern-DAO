#include "layout.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace dao::vita::gxm {
namespace {
bool validDimension(unsigned side)
{
    return side && side <= 4096 && !(side & (side - 1));
}

struct Level {
    unsigned columns, rows, bytes;
    std::size_t size() const { return columns * rows * bytes; }
};

Level level(unsigned w, unsigned h, unsigned format)
{
    if (format == rgba8) return {w, h, 4};
    return {(w + 3) / 4, (h + 3) / 4, format == bc1 ? 8u : 16u};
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

struct Vec {
    float x, y, z;
};
Vec cross(Vec a, Vec b)
{
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
float dot(Vec a, Vec b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
Vec axis(const float *m) { return {m[0], m[1], m[2]}; }

unsigned channel(float value)
{
    if (!(value > 0)) return 0;
    if (value >= 255) return 255;
    return static_cast<unsigned>(value + .5f);
}
} // namespace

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

gfx::Matrix projection(const gfx::Matrix &clip)
{
    gfx::Matrix rows;
    for (unsigned i = 0; i < 4; ++i) {
        rows[i]      = clip[4*i];
        rows[4 + i]  = -clip[4*i + 1];
        rows[8 + i]  = 2 * clip[4*i + 2] - clip[4*i + 3];
        rows[12 + i] = clip[4*i + 3];
    }
    return rows;
}

gfx::Matrix pixels()
{
    auto m = gfx::identity;
    m[0] = 2.f / width;
    m[5] = -2.f / height;
    m[3] = -1;
    m[7] = 1;
    return m;
}

void illuminate(const Header &header, const float *model, const Vertex *vertices,
                const Mesh &mesh, std::uint32_t tint, std::uint32_t *out)
{
    // Inverse transpose up to a common positive scale, including reflections.
    const Vec a = axis(model), b = axis(model + 4), c = axis(model + 8);
    const Vec x = cross(b, c), y = cross(c, a), z = cross(a, b);
    const Vec sun = axis(header.sun);
    const float sunSquared = dot(sun, sun);
    const float orientation = dot(a, x) < 0 ? -1.f : 1.f;
    const float sunScale = sunSquared > 0 ? 1.f / std::sqrt(sunSquared) : 0;
    if (!mesh.vertexCount || mesh.vertexCount > 65536)
        throw std::runtime_error("Invalid lighting vertex count");
    const float material[3] = {float(tint & 255) / 255, float((tint >> 8) & 255) / 255,
                               float((tint >> 16) & 255) / 255};
    for (unsigned i = 0; i < mesh.vertexCount; ++i) {
        const Vertex &v = vertices[i];
        const Vec n{x.x*v.nx + y.x*v.ny + z.x*v.nz, x.y*v.nx + y.y*v.ny + z.y*v.nz,
                    x.z*v.nx + y.z*v.ny + z.z*v.nz};
        const float squared = dot(n, n);
        const float scale = squared > 0 ? orientation / std::sqrt(squared) : 0;
        const float direct = std::max(0.f, dot(sun, n) * scale * sunScale);
        const float ambient = .9f + .25f * n.z * scale;
        const unsigned alpha = ((v.rgba >> 24) * (tint >> 24) + 127) / 255;
        unsigned rgba = alpha << 24;
        for (unsigned k = 0; k < 3; ++k) {
            const float light = (mesh.flags & unlit) ? 1 : ambient * header.ambient[k] + direct * header.direct[k];
            const float color = float((v.rgba >> (k * 8)) & 255) * material[k];
            rgba |= channel(color * light) << (k * 8);
        }
        out[i] = rgba;
    }
}
} // namespace dao::vita::gxm
