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

struct Image {
    std::uint32_t width, height;
    std::vector<std::uint8_t> rgba;
};

struct Geometry {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Image> textures;
};

struct Transform {
    Matrix clip = identity;
    // Each normal-matrix column ends with one surface parameter. This
    // keeps the object data within Vulkan's minimum 128 push-constant bytes.
    std::array<float, 12> normal{1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0};
    std::array<float, 4> tint{1, 1, 1, 0};
    void surface(float terrainRepeats, float fogDensity, float lightmapWeight) {
        normal[3] = terrainRepeats;
        normal[7] = fogDensity;
        normal[11] = lightmapWeight;
    }
};

struct Draw {
    std::uint32_t first, count, texture;
    Transform transform{};
    // MaskA and MaskA2 select palette layers. The final map is baked light.
    std::array<std::uint32_t, 3> maps{};
};

struct Frame {
    std::array<float, 4> clear{0.26f, 0.35f, 0.49f, 1.0f};
    std::vector<Draw> draws;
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
    void upload(const Geometry &geometry);
    // Returns false when the window surface must be resized.
    bool render(const Frame &frame, Image *readback = nullptr);
    void resize(std::uint32_t width, std::uint32_t height);
private:
    struct Impl;
    std::unique_ptr<Impl> p;
};

} // namespace dao::gfx
