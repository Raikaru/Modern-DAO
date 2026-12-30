#pragma once

#include "device.h"
#include "layout.h"
#include "pose_copies.h"
#include "visibility.h"
#ifdef DAO_GXM_REUSE_LIGHTS
#include "dynamic_lights.h"
#endif
#ifdef DAO_GXM_PARALLEL_ACTORS
#include "../worker.h"
#endif
#include <array>

namespace dao::vita::gxm {
class VertexReuse;

struct Draw {
    const TexturedVertex *vertices;
    const std::uint8_t *indices;
    const SceGxmTexture *texture;
    const std::uint32_t *colors;
    unsigned count;
    bool wide, cut, blend;
#ifdef DAO_GXM_CULL_STATIC
    gfx::Cull front;
#endif
#ifdef DAO_GXM_STABLE_DEPTH
    bool atClear;
    const std::uint8_t *reverse;
    unsigned reverseCount;
#endif
    gfx::Matrix clip;
};

class Assets {
public:
    explicit Assets(const Upload &);
    void prepare(const Frame &, unsigned slot, std::vector<Draw> &out);
    void measure(gfx::Usage &) const;
    RendererMetadata metadata() const;
    texture_cache::Stats textureStats() const;

private:
    static constexpr unsigned none = ~0u;
    struct Geometry {
        Mesh mesh;
        unsigned indexOffset;
        bool wide;
        unsigned actor = none;
        unsigned firstBounds = none;
#ifdef DAO_GXM_REORDER_OPAQUE
        unsigned opaqueOffset = none;
#endif
#ifdef DAO_GXM_STABLE_DEPTH
        unsigned reverseOffset = none;
        Bounds box{};
#endif
    };
    struct Light {
        unsigned mesh;
        std::uint32_t tint;
        const std::uint32_t *stream = nullptr;
#ifdef DAO_GXM_CULL_STATIC
        gfx::Cull front = gfx::Cull::none;
#endif
    };
    struct Actor {
        unsigned first;
        // A pose may be read by both in-flight frames. The renderer waits
        // for one frame slot at a time before reusing its streams.
        unsigned colorCopy[2] = {none,none};
        unsigned latest = 1;
        std::uint32_t revision = 0, tint = 0;
        PoseCopies positions{};
        std::array<float,9> basis{};
        bool animated = false;
#ifdef DAO_GXM_PARALLEL_ACTORS
        const TexturedVertex *vertices = nullptr;
        const std::uint32_t *colors = nullptr;
#endif
    };

    void loadTextures(const Upload &);
    void loadGeometry(const Upload &, VertexReuse &);
    void loadLighting(const Upload &, VertexReuse &);
    void stageActor(Actor &, const Batch &, const Mesh &, unsigned slot, Draw &);
    void reserveFrame(unsigned slot, std::uint64_t vertexCount, std::uint64_t colorCount);

    Header header;
    std::vector<SceGxmTexture> textures[2];
    std::vector<unsigned> offsets[2];
    std::vector<Geometry> geometry;
    std::vector<Bounds> bounds;
    std::vector<Light> lighting;
    std::vector<LightInput> material;
    std::vector<Actor> actors;
    std::vector<Draw *> destinations; // first draw of each animated mesh
    Block texels, vertices, indices, colors;
    // Destroy the I/O worker before unmapping its destination pool.
    std::unique_ptr<texture_cache::Cache> cache;
    Block poses[2];
    std::unique_ptr<Block> fallback[2];
#ifdef DAO_GXM_REUSE_LIGHTS
    DynamicLights lights[2];
#endif
    unsigned animatedCapacity = 0, mipLevels = 0, compressed = 0;
#ifdef DAO_GXM_PARALLEL_ACTORS
    void stageActors();
    const Frame *actorFrame = nullptr;
    unsigned actorSlot = 0;
    std::unique_ptr<AreaWorker> actorWorker;
#endif
};
} // namespace dao::vita::gxm
