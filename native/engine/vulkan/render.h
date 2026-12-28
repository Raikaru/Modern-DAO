#pragma once

#include "program.h"
#include "vulkan_frames.h"
#include <d3d9.h>

#include <array>
#include <memory>
#include <vector>

namespace dao::gfx::game {

struct ResidentImage;
struct Region;

struct PixelFormat {
    VkFormat format;
    unsigned bytes;
    bool blocked = false;
    VkImageAspectFlags aspects = VK_IMAGE_ASPECT_COLOR_BIT;
    VkFormat srgb = VK_FORMAT_UNDEFINED;
    VkComponentMapping sample{};
    bool depth() const { return (aspects & VK_IMAGE_ASPECT_DEPTH_BIT) != 0; }
    bool stencil() const { return (aspects & VK_IMAGE_ASPECT_STENCIL_BIT) != 0; }
    unsigned blocks(unsigned size) const { return blocked ? (size + 3) / 4 : size; }
};
PixelFormat pixelFormat(D3DFORMAT format);

struct Pixels {
    unsigned width, height, depth, rowBytes, sliceBytes;
    std::vector<std::uint8_t> bytes;
    bool dirty = false;
    bool written = false;
    bool locked = false;
    void prepare();
};

struct Texture {
    Texture(D3DFORMAT format, Dimension type, unsigned width, unsigned height, unsigned depth,
            unsigned levels, DWORD usage, D3DPOOL pool);
    D3DFORMAT format;
    PixelFormat pixel;
    Dimension type;
    DWORD usage;
    D3DPOOL pool;
    unsigned levels, layers, lod = 0;
    std::vector<Pixels> planes;
    std::shared_ptr<ResidentImage> resident;
    bool needsUpload = true;
    void markDirty(Pixels &p) {
        p.dirty = needsUpload = true;
        p.written = false;
    }
    bool attachment() const { return (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) != 0; }
    Pixels &plane(unsigned level, unsigned layer = 0) { return planes.at(level + layer * levels); }
};

struct View {
    Texture *texture = nullptr;
    unsigned level = 0, layer = 0;
    Pixels &pixels() const { return texture->plane(level, layer); }
    explicit operator bool() const { return texture != nullptr; }
    bool operator==(const View &other) const {
        return texture == other.texture && level == other.level && layer == other.layer;
    }
};

struct MeshBuffer {
    explicit MeshBuffer(unsigned length, DWORD usage) : bytes(length), dynamic(usage & D3DUSAGE_DYNAMIC) {}
    std::vector<std::uint8_t> bytes;
    bool dynamic, locked = false;
    // A relock drops this allocation. Submitted frames retain their copy.
    std::shared_ptr<Region> resident;
};

struct Stream {
    MeshBuffer *buffer = nullptr;
    unsigned offset = 0, stride = 0, frequency = 1;
};

struct Constants {
    std::array<std::array<float, 4>, floatRegisterCapacity> floats{};
    std::array<std::array<int, 4>, 16> integers{};
    std::array<std::array<int, 4>, 16> booleans{};
    std::array<std::uint64_t, 3> revisions{};
};

struct Sampling {
    std::array<DWORD, D3DSAMP_DMAPOFFSET + 1> data{};
    DWORD &operator[](unsigned i) { return data[i]; }
    DWORD operator[](unsigned i) const { return data[i]; }
};

struct State {
    std::array<DWORD, D3DRS_BLENDOPALPHA + 1> rs{};
    std::array<Sampling, textureSlots> samplers{};
    std::array<Texture *, textureSlots> textures{};
    std::array<Stream, 16> streams{};
    MeshBuffer *indices = nullptr;
    D3DFORMAT indexFormat = D3DFMT_INDEX16;
    using Elements = std::vector<D3DVERTEXELEMENT9>;
    const Elements *elements = nullptr;
    const Program *vertex = nullptr, *fragment = nullptr;
    Constants vs{}, ps{};
    std::array<View, 4> colors{};
    View depth{};
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    State();
};

struct Batch {
    D3DPRIMITIVETYPE topology;
    unsigned primitives;
    int base = 0;
    unsigned minimum = 0, vertices = 0, startIndex = 0;
    bool indexed = false;
    // UP draws supply transient data in place of the bound streams.
    const void *verticesUP = nullptr, *indicesUP = nullptr;
    unsigned strideUP = 0;
    D3DFORMAT formatUP = D3DFMT_INDEX16;
};

class Campaign {
public:
    Campaign(unsigned width, unsigned height, SDL_Window *window, bool vsync);
    ~Campaign();
    Campaign(const Campaign &) = delete;
    Campaign &operator=(const Campaign &) = delete;
    void draw(const State &state, const Batch &batch);
    void clear(const State &state, DWORD flags, DWORD color, float depth, DWORD stencil,
               unsigned count, const D3DRECT *rectangles);
    void copy(View source, const RECT *src, View dest, const RECT *dst, bool linear);
    void read(View surface);
    void present(View backbuffer);
    void resize(unsigned width, unsigned height, bool vsync);
    void generate(Texture &texture);
    bool supports(D3DFORMAT format, DWORD usage) const;
private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

} // namespace dao::gfx::game
