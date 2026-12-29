#pragma once

#include "layout.h"

namespace dao::vita::gxm::lighting {
struct Vec {
    float x, y, z;
};

// Columns of the normal transform before orientation and normalization.
struct Light {
    Vec x, y, z, sun;
    float orientation, sunScale, material[3];
};

#ifdef DAO_LIGHTING_NEON
void packNeon(TexturedVertex *dst, const Vertex *src, unsigned count);
// Consume complete groups. The caller handles up to three trailing vertices.
unsigned illuminateNeon(const Light &, const Header &, const Vertex *, unsigned count,
                        std::uint32_t tint, std::uint32_t *out);
#endif
} // namespace dao::vita::gxm::lighting
