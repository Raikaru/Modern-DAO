#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct SDL_Window;

namespace dao::gfx {

// Column-major transforms. The caller supplies a right-handed projection
// with Vulkan's [0,1] depth range and a downward viewport Y axis.
using Matrix = std::array<float, 16>;
constexpr Matrix identity{1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1};

struct Vertex {
    float x, y, z;
    float u, v;
    float nx, ny, nz;
    std::uint32_t rgba = 0xffffffff;
    float lightU = 0, lightV = 0;
};

enum class Format { rgba8, bc1, bc2, bc3 };
struct Image {
    std::uint32_t width, height;
    // Tightly packed levels, largest first. Readbacks are always RGBA8.
    std::vector<std::uint8_t> rgba;
    Format format = Format::rgba8;
    std::uint32_t levels = 1;
    bool opaque = false;
};

struct Geometry {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Image> textures;
};

struct Transform {
    Matrix clip = identity;
    // Each normal-matrix column ends with one surface parameter, making
    // a complete instance eight vec4 vertex attributes.
    std::array<float, 12> normal{1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0};
    std::array<float, 4> tint{1, 1, 1, 0};
    void surface(float terrainRepeats, float fogDensity, float lightmapWeight) {
        normal[3] = terrainRepeats;
        normal[7] = fogDensity;
        normal[11] = lightmapWeight;
    }
};

enum class Cull { none, frontCCW, frontCW }; // front winding to retain
struct Draw {
    std::uint32_t first, count, texture;
    Transform transform{};
    // MaskA and MaskA2 select palette layers. The final map is baked light.
    std::array<std::uint32_t, 3> maps{};
    Cull cull = Cull::none;
    // Straight alpha, depth tested with writes disabled. Order these draws
    // after depth-writing surfaces and sort back to front if they overlap.
    bool alphaBlend = false;
};

struct Lighting {
    std::array<float,4> sun{-0.48f, -0.36f, 0.8f, 0};
    std::array<float,4> direct{0.71f, 0.63f, 0.50f, 0};
    std::array<float,4> ambient{0.46f, 0.49f, 0.53f, 0};
    std::array<float,4> fog{0.60f, 0.67f, 0.64f, 1};
};

struct Frame {
    std::array<float, 4> clear{0.26f, 0.35f, 0.49f, 1.0f};
    std::vector<Draw> draws;
    bool batch = true; // Coalesce adjacent equal meshes and material bindings.
    Lighting lighting{};
};

struct Timing {
    std::uint64_t serial = 0, triangles = 0;
    std::uint32_t draws = 0, instances = 0, bindings = 0;
    double cpuMs = 0, waitMs = 0;
    double gpuMs = -1; // Negative on queues without timestamp support.
};

struct Usage {
    std::uint64_t geometryBytes = 0, textureBytes = 0, targetBytes = 0;
    std::uint64_t stagingBytes = 0, instanceBytes = 0, compressedTextures = 0, mipLevels = 0;
    double pipelineMs = 0;
};

// One renderer owns its Vulkan resources. Pass a null window for a
// headless frame. A non-null window must outlive the renderer.
class Renderer {
public:
    Renderer(std::uint32_t width, std::uint32_t height, SDL_Window *window = nullptr);
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;
    std::string deviceName() const;
    std::uint32_t vendor() const;
    bool hardware() const;
    bool supportsBC() const;
    Usage usage() const;
    // Consume up to 512 completed samples. Drain before ending a benchmark.
    std::vector<Timing> takeTimings(bool drain = false);
    void upload(const Geometry &geometry);
    // Queues up to two frames. Readbacks wait for the requested frame.
    // Returns false when the window surface must be resized.
    bool render(const Frame &frame, Image *readback = nullptr);
    void resize(std::uint32_t width, std::uint32_t height);
private:
    friend class VulkanFrames;
    struct Impl;
    std::unique_ptr<Impl> p;
};

} // namespace dao::gfx
