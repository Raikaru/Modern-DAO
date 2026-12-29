#include "layout.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dao::vita::gxm {
namespace {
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
