#include "program.h"

#include "shader_words.h"
#include <cstdio>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace dao::gfx::game {
namespace {
std::atomic<std::uint32_t> nextId{1};
constexpr vkd3d_shader_compile_option version = {
    VKD3D_SHADER_COMPILE_OPTION_API_VERSION, VKD3D_SHADER_API_VERSION_1_18};

vkd3d_shader_compile_info request(const Program &program, const void *chain)
{
    vkd3d_shader_compile_info info{};
    info.type = VKD3D_SHADER_STRUCTURE_TYPE_COMPILE_INFO;
    info.source = {program.code.data(), program.code.size() * sizeof(std::uint32_t)};
    info.source_type = VKD3D_SHADER_SOURCE_D3D_BYTECODE;
    info.target_type = VKD3D_SHADER_TARGET_SPIRV_BINARY;
    info.options = &version;
    info.option_count = 1;
    info.log_level = VKD3D_SHADER_LOG_ERROR;
    info.next = chain;
    return info;
}

unsigned registerType(std::uint32_t token)
{
    return ((token & D3DSP_REGTYPE_MASK) >> D3DSP_REGTYPE_SHIFT) |
           ((token & D3DSP_REGTYPE_MASK2) >> D3DSP_REGTYPE_SHIFT2);
}

// Bound the leading portion of the float bank an SM2/3 program can read.
// Relative indexing includes the whole palette, even if only c0 appears
// in the bytecode. Matrix instructions read consecutive registers.
unsigned floatRegisterCount(const std::vector<std::uint32_t> &code)
{
    unsigned limit = 0;
    for (std::size_t i = 1; i < code.size();) {
        const auto token = code[i++];
        const auto op = token & D3DSI_OPCODE_MASK;
        const auto count = op == D3DSIO_COMMENT ? (token >> 16) & 0x7fff : (token >> 24) & 15;
        i += count; // Program::length already validated the instruction bounds.
        if (op == D3DSIO_COMMENT || op == D3DSIO_DEF || op == D3DSIO_DEFI || op == D3DSIO_DEFB ||
            op == D3DSIO_DCL) continue;
        const unsigned rows = (op == D3DSIO_M4x4 || op == D3DSIO_M3x4) ? 4 :
                              (op == D3DSIO_M4x3 || op == D3DSIO_M3x3) ? 3 : op == D3DSIO_M3x2 ? 2 : 1;
        for (auto j = i - count; j < i; ++j) {
            const auto operand = code[j];
            const auto type = registerType(operand);
            if (type == D3DSPR_CONST2 || type == D3DSPR_CONST3 || type == D3DSPR_CONST4)
                return floatRegisterCapacity;
            if (type != D3DSPR_CONST) continue;
            if (operand & D3DSHADER_ADDRMODE_RELATIVE) return floatRegisterCapacity;
            limit = std::max(limit, (operand & D3DSP_REGNUM_MASK) + rows);
        }
    }
    return limit ? std::min(limit, floatRegisterCapacity) : floatRegisterCapacity;
}

// Several material shaders write a second color even during single-target
// portrait passes. Those outputs are write-only in shader models 2 and 3.
// Drop only side-effect-free writes to absent auxiliary colors. Preserve
// oC0 for alpha testing, all control flow, constants and comment payloads.
std::vector<std::uint32_t> specialize(const Program &p, unsigned colors)
{
    std::vector<std::uint32_t> selected;
    std::size_t start = 0;
    for (std::size_t i = 1; i < p.code.size();) {
        const auto token = p.code[i];
        const auto op = token & D3DSI_OPCODE_MASK;
        const auto count = op == D3DSIO_COMMENT ? (token >> 16) & 0x7fff : (token >> 24) & 15;
        const auto next = i + 1 + count; // bounded by Program::length
        // A legacy IF bN sometimes has the identity vector swizzle.
        // The register holds just one boolean, so explicitly select bN.x.
        if (op == D3DSIO_IF && count == 1 && registerType(p.code[i + 1]) == D3DSPR_CONSTBOOL &&
            (p.code[i + 1] & D3DSP_SWIZZLE_MASK) == D3DSP_NOSWIZZLE) {
            selected.insert(selected.end(), p.code.begin() + start, p.code.begin() + i + 1);
            selected.push_back(p.code[i + 1] & ~D3DSP_SWIZZLE_MASK);
            start = next;
        }
        if (!p.vertex && count && (op == D3DSIO_MOV || op == D3DSIO_MAD || op == D3DSIO_MUL)) {
            const auto dst = p.code[i + 1];
            const auto type = registerType(dst);
            const auto index = dst & D3DSP_REGNUM_MASK;
            if (type == D3DSPR_COLOROUT && index > 0 && index < 4 && !(colors & (1u << index))) {
                selected.insert(selected.end(), p.code.begin() + start, p.code.begin() + i);
                start = next;
            }
        }
        i = next;
    }
    if (start) selected.insert(selected.end(), p.code.begin() + start, p.code.end());
    return selected;
}

struct Messages {
    char *value = nullptr;
    ~Messages() { vkd3d_shader_free_messages(value); }
    void check(int result) {
        if (result < 0) {
            std::fprintf(stderr, "Shader compiler error %d: %s\n", result, value ? value : "no message");
            throw std::runtime_error(value ? value : "Invalid shader bytecode");
        }
    }
};

struct Descriptors {
    vkd3d_shader_scan_descriptor_info info{VKD3D_SHADER_STRUCTURE_TYPE_SCAN_DESCRIPTOR_INFO};
    ~Descriptors() { vkd3d_shader_free_scan_descriptor_info(&info); }
};

struct Binary {
    vkd3d_shader_code data{};
    ~Binary() { vkd3d_shader_free_shader_code(&data); }
};
} // namespace

std::size_t Program::length(const std::uint32_t *tokens, std::size_t limit)
{
    if (!tokens || !limit) return 0;
    auto version = tokens[0] >> 16;
    auto major = (tokens[0] >> 8) & 255;
    if ((version != 0xfffe && version != 0xffff) || (major != 2 && major != 3)) return 0;
    for (std::size_t i = 1; i < limit;) {
        auto instruction = tokens[i++];
        if (instruction == 0xffff) return i;
        auto parameters = (instruction & 65535) == 0xfffe ?
            ((instruction >> 16) & 0x7fff) : ((instruction >> 24) & 15);
        if (parameters > limit - i) return 0;
        i += parameters;
    }
    return 0;
}

Program::Program(const std::uint32_t *tokens, std::size_t words) : id(nextId++)
{
    const auto n = length(tokens, words);
    if (!n) throw std::invalid_argument("Missing shader end token");
    vertex = (tokens[0] >> 16) == 0xfffe;
    code.assign(tokens, tokens + n);
    floatRegisters = floatRegisterCount(code);
    Descriptors resources;
    signature.type = VKD3D_SHADER_STRUCTURE_TYPE_SCAN_SIGNATURE_INFO;
    resources.info.next = &signature;
    auto info = request(*this, &resources.info);
    Messages messages;
    messages.check(vkd3d_shader_scan(&info, &messages.value));
    for (unsigned i = 0; i < resources.info.descriptor_count; ++i) {
        const auto &d = resources.info.descriptors[i];
        const unsigned slot = d.register_index;
        if (d.type == VKD3D_SHADER_DESCRIPTOR_TYPE_CBV && slot < 3)
            constants |= 1u << slot;
        if (d.type != VKD3D_SHADER_DESCRIPTOR_TYPE_SRV || slot >= textures.size()) continue;
        switch (d.resource_type) {
        case VKD3D_SHADER_RESOURCE_TEXTURE_CUBE: textures[slot] = Dimension::cube; break;
        case VKD3D_SHADER_RESOURCE_TEXTURE_3D: textures[slot] = Dimension::volume; break;
        default: textures[slot] = Dimension::image; break;
        }
    }
}

Program::~Program()
{
    vkd3d_shader_free_scan_signature_info(&signature);
}

std::vector<std::uint32_t> Program::compile(const Program *fragment, ShaderOptions options) const
{
    const auto stage = vertex ? VKD3D_SHADER_VISIBILITY_VERTEX : VKD3D_SHADER_VISIBILITY_PIXEL;
    vkd3d_shader_d3dbc_source_info legacy{VKD3D_SHADER_STRUCTURE_TYPE_D3DBC_SOURCE_INFO};
    legacy.shadow_samplers = options.shadows;
    vkd3d_shader_spirv_target_info target{VKD3D_SHADER_STRUCTURE_TYPE_SPIRV_TARGET_INFO, &legacy};
    target.environment = VKD3D_SHADER_SPIRV_ENVIRONMENT_VULKAN_1_1;
    vkd3d_shader_parameter alpha[2]{};
    if (!vertex && options.alphaFunction != VKD3D_SHADER_COMPARISON_FUNC_ALWAYS) {
        alpha[0].name = VKD3D_SHADER_PARAMETER_NAME_ALPHA_TEST_FUNC;
        alpha[0].type = VKD3D_SHADER_PARAMETER_TYPE_IMMEDIATE_CONSTANT;
        alpha[0].data_type = VKD3D_SHADER_PARAMETER_DATA_TYPE_UINT32;
        alpha[0].u.immediate_constant.u.u32 = options.alphaFunction;
        alpha[1].name = VKD3D_SHADER_PARAMETER_NAME_ALPHA_TEST_REF;
        alpha[1].type = VKD3D_SHADER_PARAMETER_TYPE_IMMEDIATE_CONSTANT;
        alpha[1].data_type = VKD3D_SHADER_PARAMETER_DATA_TYPE_FLOAT32;
        alpha[1].u.immediate_constant.u.f32 = options.alphaReference / 255.0f;
        target.parameters = alpha;
        target.parameter_count = 2;
    }

    vkd3d_shader_interface_info layout{VKD3D_SHADER_STRUCTURE_TYPE_INTERFACE_INFO, &target};
    vkd3d_shader_resource_binding banks[3]{};
    for (unsigned i = 0; i < 3; ++i) {
        banks[i] = {VKD3D_SHADER_DESCRIPTOR_TYPE_CBV, 0, i, stage,
                    VKD3D_SHADER_BINDING_FLAG_BUFFER, {0, i + (vertex ? 0u : 3u), 1}};
    }
    layout.bindings = banks;
    layout.binding_count = 3;
    vkd3d_shader_combined_resource_sampler samples[pixelSlots]{};
    for (unsigned slot = 0; slot < (vertex ? vertexSlots : pixelSlots); ++slot) {
        if (textures[slot] == Dimension::none) continue;
        samples[layout.combined_sampler_count++] = {0, slot, 0, slot, stage,
            VKD3D_SHADER_BINDING_FLAG_IMAGE, {0, textureBinding + slot + (vertex ? pixelSlots : 0), 1}};
    }
    layout.combined_samplers = samples;

    vkd3d_shader_varying_map_info mapping{VKD3D_SHADER_STRUCTURE_TYPE_VARYING_MAP_INFO, &layout};
    std::vector<vkd3d_shader_varying_map> varyings;
    if (vertex && fragment) {
        varyings.resize(fragment->signature.input.element_count);
        vkd3d_shader_build_varying_map(&signature.output, &fragment->signature.input,
                                       &mapping.varying_count, varyings.data());
        mapping.varying_map = varyings.data();
    }
    auto info = request(*this, vertex && fragment ? static_cast<const void *>(&mapping) : &layout);
    const auto selected = specialize(*this, options.colors);
    if (!selected.empty()) info.source = {selected.data(), selected.size() * sizeof(std::uint32_t)};
    Binary output;
    Messages messages;
    const int result = vkd3d_shader_compile(&info, &output.data, &messages.value);
    // A failed SPIR-V compile frees its output but leaves the pointer set.
    if (result < 0) output.data = {};
    messages.check(result);
    if (!output.data.code || output.data.size % 4) throw std::runtime_error("Malformed SPIR-V");
    std::vector<std::uint32_t> binary(output.data.size / 4);
    std::memcpy(binary.data(), output.data.code, output.data.size);
    return binary;
}

// POSITIONT bypasses the previously bound vertex program. Restore clip
// coordinates from window XYZ and reciprocal W. Only the engine's movie
// and glyph layouts are needed here. Preserve their UV and diffuse color.
const Program &screenVertex()
{
    using namespace sm3;
    constexpr DWORD w = 0xffu << D3DSP_SWIZZLE_SHIFT;
    static constexpr DWORD words[]{
        D3DVS_VERSION(3, 0),
        dcl, operand | D3DDECLUSAGE_POSITIONT, dst(D3DSPR_INPUT, 0),
        dcl, operand | D3DDECLUSAGE_TEXCOORD, dst(D3DSPR_INPUT, 1),
        dcl, operand | D3DDECLUSAGE_COLOR, dst(D3DSPR_INPUT, 2),
        dcl, operand | D3DDECLUSAGE_POSITION, dst(D3DSPR_OUTPUT, 0),
        dcl, operand | D3DDECLUSAGE_TEXCOORD, dst(D3DSPR_OUTPUT, 1),
        dcl, operand | D3DDECLUSAGE_COLOR, dst(D3DSPR_OUTPUT, 2),
        op(D3DSIO_MAD, 4), dst(D3DSPR_TEMP, 0), src(D3DSPR_INPUT, 0),
            src(D3DSPR_CONST, 0), src(D3DSPR_CONST, 1),
        op(D3DSIO_RCP, 2), dst(D3DSPR_TEMP, 1, D3DSP_WRITEMASK_3), src(D3DSPR_INPUT, 0, w),
        op(D3DSIO_MUL, 3), dst(D3DSPR_OUTPUT, 0), src(D3DSPR_TEMP, 0), src(D3DSPR_TEMP, 1, w),
        mov, dst(D3DSPR_OUTPUT, 1), src(D3DSPR_INPUT, 1),
        mov, dst(D3DSPR_OUTPUT, 2), src(D3DSPR_INPUT, 2),
        D3DSIO_END
    };
    static const Program program(reinterpret_cast<const std::uint32_t *>(words), std::size(words));
    return program;
}

} // namespace dao::gfx::game
