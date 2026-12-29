#pragma once

#include "format.h"
#include "contact.h"
#include "texture_cache/cache.h"
#include "../../renderer.h" // shared dao::gfx data types from native
#include <memory>
#include <vector>

namespace dao::vita {
// A real handheld returned a count that wrapped after 65536 vblanks.
// Use the lower 16 bits for adjacent observations on either counter width.
// This is only for frame intervals, never for timing suspend or timeouts.
constexpr unsigned refreshDelta(std::uint32_t current, std::uint32_t previous)
{
    return static_cast<std::uint16_t>(current-previous);
}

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
    const texture_cache::Prepared *streamed = nullptr;
};

struct Batch {
    std::uint32_t mesh;
    gfx::Matrix clip;  // local to clip, column-major, downward Y, depth [0,1]
    gfx::Matrix model; // local to world
    std::uint32_t tint = 0xffffffffu; // multiplied by color, R in low byte
    const Vertex *animated = nullptr;  // vertexCount vertices, valid until render returns
    std::uint32_t instance = 0xffffffffu;
    float projectedPixels = 0;
    // A nonzero value identifies the current vertex data for this mesh.
    // Uploads reset the namespace. Zero always requests a fresh copy.
    std::uint32_t poseRevision = 0;
};
struct Rect {
    std::uint16_t x, y, w, h;
    std::uint32_t rgba; // R in low byte, native 960x544 pixel coordinates
};
struct Frame {
    std::uint32_t clear = 0xffa08060u;
    std::vector<Batch> batches;
    std::vector<Rect> ui;
    GroundContacts contacts;
    bool paced = false;  // Require two refreshes per displayed gameplay frame.
};

// Wall times from the last scene submission to the display callback and
// its vblank. They include queuing and callback scheduling, not just GPU work.
struct Presentation {
    std::uint64_t serial = 0, readyUs = 0, presentedUs = 0, intervalUs = 0;
    std::uint32_t vblanks = 0, dropped = 0;
};

// Retained CPU-side array capacities and optional pose upload stack.
// Separate from gfx::Usage, whose counters feed the fixed benchmark CSV.
struct RendererMetadata {
    std::uint64_t geometry = 0, lighting = 0, actors = 0, textures = 0, draws = 0, workerStack = 0;
    std::uint64_t bytes() const { return geometry + lighting + actors + textures + draws + workerStack; }
};

class Renderer {
public:
    virtual ~Renderer() = default;
    virtual void upload(const Upload &) = 0;
    virtual void resize(unsigned width, unsigned height) = 0;
    virtual gfx::Usage usage() const = 0;
    virtual RendererMetadata metadata() const { return {}; }
    virtual texture_cache::Stats textureStats() const { return {}; }
    virtual unsigned contactsDrawn() const { return 0; }
    virtual void trackPresentation(bool) {}
    virtual bool pollPresentation(Presentation &) { return false; }
    // CPU submission and waits in separate fields. Negative gpuMs when unavailable.
    // Readback, when requested, returns the fully composited 960x544 RGBA8 screen.
    virtual gfx::Timing render(const Frame &, gfx::Image *readback = nullptr) = 0;
};

#ifdef DAO_VITA
std::unique_ptr<Renderer> makeGxmRenderer(unsigned width, unsigned height);
#endif
} // namespace dao::vita
