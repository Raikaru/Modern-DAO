#pragma once

#include "format.h"
#include "../../renderer.h" // shared dao::gfx data types from native
#include <memory>
#include <vector>

namespace dao::vita {
// An immutable view valid through upload(). Geometry is indexed relative
// to each mesh, as in the offline format. Static data can be reclaimed
// after the backend caches it.
struct Upload {
    const Header &header;
    const Mesh *meshes;
    const Vertex *vertices;
    const std::uint16_t *indices;
    const Texture *textures;
    const std::uint8_t *texels;
    const Instance *instances;
};

struct Batch {
    std::uint32_t mesh;
    gfx::Matrix clip;  // local to clip, column-major, downward Y, depth [0,1]
    gfx::Matrix model; // local to world
    std::uint32_t tint = 0xffffffffu; // multiplied by color, R in low byte
    const Vertex *animated = nullptr;  // vertexCount vertices, valid until render returns
    std::uint32_t instance = 0xffffffffu;
};
struct Rect {
    std::uint16_t x, y, w, h;
    std::uint32_t rgba; // R in low byte, native 960x544 pixel coordinates
};
struct Frame {
    std::uint32_t clear = 0xffa08060u;
    std::vector<Batch> batches;
    std::vector<Rect> ui;
};

class Renderer {
public:
    virtual ~Renderer() = default;
    virtual void upload(const Upload &) = 0;
    virtual void resize(unsigned width, unsigned height) = 0;
    virtual gfx::Usage usage() const = 0;
    // CPU submission and waits in separate fields. Negative gpuMs when unavailable.
    // Readback, when requested, returns the fully composited 960x544 RGBA8 screen.
    virtual gfx::Timing render(const Frame &, gfx::Image *readback = nullptr) = 0;
};

#ifdef DAO_VITA
std::unique_ptr<Renderer> makeGxmRenderer(unsigned width, unsigned height);
#endif
} // namespace dao::vita
