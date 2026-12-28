#pragma once

#include <vkd3d_shader.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dao::gfx::game {

constexpr unsigned pixelSlots = 16, vertexSlots = 4, textureSlots = pixelSlots + vertexSlots;
constexpr unsigned textureBinding = 6; // two stages, each with float, integer and boolean registers
constexpr unsigned floatRegisterCapacity = 256;
enum class Dimension : std::uint8_t { none, image, cube, volume };

struct ShaderOptions {
    std::uint32_t shadows = 0;
    std::uint8_t alphaFunction = 8;
    std::uint8_t alphaReference = 0;
    std::uint8_t colors = 15;
};

// Shader model 2 and 3 declarations map the engine's vertex semantics to
// registers, not necessarily to the order of the vertex buffer elements.
struct Program {
    explicit Program(const std::uint32_t *tokens, std::size_t words);
    ~Program();
    Program(const Program &) = delete;
    Program &operator=(const Program &) = delete;
    static std::size_t length(const std::uint32_t *tokens, std::size_t limit);
    std::vector<std::uint32_t> compile(const Program *fragment, ShaderOptions options = {}) const;
    bool vertex;
    std::uint32_t id;
    std::vector<std::uint32_t> code;
    vkd3d_shader_scan_signature_info signature{};
    std::array<Dimension, pixelSlots> textures{};
    std::uint32_t constants = 0;
    unsigned floatRegisters = 0;
};

const Program &screenVertex();

} // namespace dao::gfx::game
