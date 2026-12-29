#include "layout.h"
#include "lighting.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>

#if defined(DAO_LIGHTING_NEON) && defined(__linux__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#endif

namespace dao::vita::gxm {
namespace {
using lighting::Vec;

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

template<class Input>
void unlitColors(const Input *vertices, unsigned count, std::uint32_t tint, std::uint32_t *out)
{
    if (tint == 0xffffffffu) {
        for (unsigned i = 0; i < count; ++i) out[i] = vertices[i].rgba;
        return;
    }
    // Products of two bytes divided by 255 have no halfway ties.
    for (unsigned i = 0; i < count; ++i) {
        const auto color = vertices[i].rgba;
        unsigned rgba = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) {
            const unsigned value = ((color >> shift) & 255) * ((tint >> shift) & 255);
            rgba |= ((value + 127) / 255) << shift;
        }
        out[i] = rgba;
    }
}

#ifdef DAO_LIGHTING_NEON
bool haveNeon()
{
#ifdef __linux__
    static const bool available = (getauxval(AT_HWCAP) & HWCAP_NEON) != 0;
    return available;
#else
    return true; // Vita Cortex-A9
#endif
}

bool vectorLighting(const Header &h, const lighting::Light &light, float sunSquared)
{
    if (!haveNeon()) return false;
    // ARMv7 NEON flushes subnormal products to zero. If each nonzero
    // cofactor is at least 2^-37, its binary32 spacing is at least 2^-60.
    // Integer vertex normals then keep every nonzero squared component
    // above the 2^-126 normal limit, even after cancellation.
    const auto safe = [](float v) { return v == 0 || std::abs(v) >= 0x1p-37f; };
    for (const Vec column : {light.x, light.y, light.z})
        if (!safe(column.x) || !safe(column.y) || !safe(column.z)) return false;
    if (sunSquared > 0 && sunSquared < 0x1p-126f) return false;
    // Keep scalar normalization for extreme light coefficients. Opposite
    // signs can amplify the last bits of a reciprocal square root.
    for (unsigned k = 0; k < 3; ++k)
        if (std::abs(h.ambient[k]) > 64 || std::abs(h.direct[k]) > 64) return false;
    return true;
}
#endif
} // namespace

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

void packVertices(TexturedVertex *dst, const Vertex *src, unsigned count)
{
#ifdef DAO_LIGHTING_NEON
    if (haveNeon()) return lighting::packNeon(dst, src, count);
#endif
    for (unsigned i = 0; i < count; ++i) {
        const auto &v = src[i];
        dst[i] = {v.x,v.y,v.z,v.u,v.v};
    }
}

template<class Input>
static void shade(const Header &header, const float *model, const Input *vertices,
                  const Mesh &mesh, std::uint32_t tint, std::uint32_t *out)
{
    const unsigned count = mesh.vertexCount;
    if (!count || count > 65536) throw std::runtime_error("Invalid lighting vertex count");
    if (mesh.flags & unlit) {
        unlitColors(vertices, count, tint, out);
        return;
    }
    // Inverse transpose up to a common positive scale, including reflections.
    const Vec a = axis(model), b = axis(model + 4), c = axis(model + 8);
    const Vec x = cross(b, c), y = cross(c, a), z = cross(a, b);
    const Vec sun = axis(header.sun);
    const float sunSquared = dot(sun, sun);
    const float orientation = dot(a, x) < 0 ? -1.f : 1.f;
    const float sunScale = sunSquared > 0 ? 1.f / std::sqrt(sunSquared) : 0;
    const lighting::Light light{x, y, z, sun, orientation, sunScale,
        {float(tint & 255) / 255, float((tint >> 8) & 255) / 255, float((tint >> 16) & 255) / 255}};

    unsigned first = 0;
#ifdef DAO_LIGHTING_NEON
    if constexpr (std::is_same_v<Input, Vertex>) {
        if (count >= 4 && vectorLighting(header, light, sunSquared))
            first = lighting::illuminateNeon(light, header, vertices, count, tint, out);
    }
#endif
    for (unsigned i = first; i < count; ++i) {
        const auto &v = vertices[i];
        const Vec n{x.x*v.nx + y.x*v.ny + z.x*v.nz, x.y*v.nx + y.y*v.ny + z.y*v.nz,
                    x.z*v.nx + y.z*v.ny + z.z*v.nz};
        const float squared = dot(n, n);
        const float scale = squared > 0 ? orientation / std::sqrt(squared) : 0;
        const float direct = std::max(0.f, dot(sun, n) * scale * sunScale);
        const float ambient = .9f + .25f * n.z * scale;
        const unsigned alpha = ((v.rgba >> 24) * (tint >> 24) + 127) / 255;
        unsigned rgba = alpha << 24;
        for (unsigned k = 0; k < 3; ++k) {
            const float intensity = ambient * header.ambient[k] + direct * header.direct[k];
            const float color = float((v.rgba >> (k * 8)) & 255) * light.material[k];
            rgba |= channel(color * intensity) << (k * 8);
        }
        out[i] = rgba;
    }
}

void illuminate(const Header &header, const float *model, const Vertex *vertices,
                const Mesh &mesh, std::uint32_t tint, std::uint32_t *out)
{
    shade(header, model, vertices, mesh, tint, out);
}

void relight(const Header &header, const float *model, const LightInput *vertices,
             const Mesh &mesh, std::uint32_t tint, std::uint32_t *out)
{
    shade(header, model, vertices, mesh, tint, out);
}
} // namespace dao::vita::gxm
