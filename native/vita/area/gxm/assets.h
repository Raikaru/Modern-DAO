#pragma once

#include "device.h"
#include "layout.h"

namespace dao::vita::gxm {
struct Draw {
    const Vertex *vertices;
    const std::uint8_t *indices;
    const SceGxmTexture *texture;
    const std::uint32_t *colors;
    unsigned count;
    bool wide, cut, blend;
    gfx::Matrix clip;
};

class Assets {
public:
    explicit Assets(const Upload &);
    void prepare(const Frame &, unsigned slot, std::vector<Draw> &out);
    void measure(gfx::Usage &) const;
    texture_cache::Stats textureStats() const;

private:
    struct Geometry {
        Mesh mesh;
        unsigned indexOffset;
        bool wide;
    };
    struct Light {
        unsigned mesh;
        std::uint32_t tint;
        const std::uint32_t *stream = nullptr;
    };

    void loadTextures(const Upload &);
    void loadGeometry(const Upload &);
    void loadLighting(const Upload &);
    void reserveFrame(unsigned slot, std::uint64_t colorCount);

    Header header;
    std::vector<SceGxmTexture> textures[2];
    std::vector<unsigned> offsets[2];
    std::vector<Geometry> geometry;
    std::vector<Light> lighting;
    Block texels, vertices, indices, colors;
    // Destroy the I/O worker before unmapping its destination pool.
    std::unique_ptr<texture_cache::Cache> cache;
    std::unique_ptr<Block> animation[2];
    unsigned animatedCapacity = 0, mipLevels = 0, compressed = 0;
};
} // namespace dao::vita::gxm
