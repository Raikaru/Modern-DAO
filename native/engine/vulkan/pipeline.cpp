#include "backend.h"
#include "pipeline_store.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <strings.h>

namespace dao::gfx::game {
namespace {
VkPrimitiveTopology topology(D3DPRIMITIVETYPE type)
{
    switch (type) {
    case D3DPT_POINTLIST: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case D3DPT_LINELIST: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case D3DPT_LINESTRIP: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case D3DPT_TRIANGLELIST: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    case D3DPT_TRIANGLESTRIP: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case D3DPT_TRIANGLEFAN: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
    default: throw std::invalid_argument("Unsupported primitive topology");
    }
}

VkFormat vertexFormat(BYTE type)
{
    // D3D shaders consume floating point inputs, including unnormalised
    // integer bone indices. Vulkan's USCALED and SSCALED do this at fetch.
    constexpr VkFormat formats[]{
        VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
        VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_USCALED,
        VK_FORMAT_R16G16_SSCALED, VK_FORMAT_R16G16B16A16_SSCALED,
        VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16A16_SNORM,
        VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16A16_UNORM,
        VK_FORMAT_A2B10G10R10_USCALED_PACK32, VK_FORMAT_A2B10G10R10_SNORM_PACK32,
        VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT
    };
    require(type < std::size(formats), "Vertex element format");
    return formats[type];
}

const D3DVERTEXELEMENT9 *attribute(const State::Elements &elements, const vkd3d_shader_signature_element &input)
{
    constexpr const char *semantics[]{"POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD",
        "TANGENT", "BINORMAL", "TESSFACTOR", "POSITIONT", "COLOR", "FOG", "DEPTH", "SAMPLE"};
    for (const auto &e : elements) {
        if (e.Usage >= std::size(semantics) || e.Type == D3DDECLTYPE_UNUSED) continue;
        if (e.UsageIndex == input.semantic_index && !strcasecmp(semantics[e.Usage], input.semantic_name))
            return &e;
    }
    return nullptr;
}

VkBlendFactor factor(DWORD v, bool alpha)
{
    switch (v) {
    case D3DBLEND_ZERO: return VK_BLEND_FACTOR_ZERO;
    case D3DBLEND_ONE: return VK_BLEND_FACTOR_ONE;
    case D3DBLEND_SRCCOLOR: return alpha ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_SRC_COLOR;
    case D3DBLEND_INVSRCCOLOR: return alpha ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case D3DBLEND_BOTHSRCALPHA:
    case D3DBLEND_SRCALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
    case D3DBLEND_BOTHINVSRCALPHA:
    case D3DBLEND_INVSRCALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case D3DBLEND_DESTALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
    case D3DBLEND_INVDESTALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case D3DBLEND_DESTCOLOR: return alpha ? VK_BLEND_FACTOR_DST_ALPHA : VK_BLEND_FACTOR_DST_COLOR;
    case D3DBLEND_INVDESTCOLOR: return alpha ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case D3DBLEND_SRCALPHASAT: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case D3DBLEND_BLENDFACTOR: return alpha ? VK_BLEND_FACTOR_CONSTANT_ALPHA : VK_BLEND_FACTOR_CONSTANT_COLOR;
    case D3DBLEND_INVBLENDFACTOR: return alpha ? VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA : VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    default: return VK_BLEND_FACTOR_ONE;
    }
}

VkCompareOp compare(DWORD value) { return VkCompareOp(std::clamp<DWORD>(value, 1, 8) - 1); }
VkStencilOp stencil(DWORD value) { return VkStencilOp(std::clamp<DWORD>(value, 1, 8) - 1); }
VkBlendOp blend(DWORD value) { return VkBlendOp(std::clamp<DWORD>(value, 1, 5) - 1); }

VkSamplerAddressMode address(DWORD mode)
{
    switch (mode) {
    case D3DTADDRESS_MIRROR: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case D3DTADDRESS_CLAMP: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case D3DTADDRESS_BORDER: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    case D3DTADDRESS_MIRRORONCE: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

float value(DWORD bits)
{
    float v;
    std::memcpy(&v, &bits, sizeof(v));
    return std::isfinite(v) ? v : 0.0f;
}
} // namespace

void Campaign::Impl::createLayouts()
{
    std::array<VkDescriptorSetLayoutBinding, textureBinding + textureSlots> entries{};
    for (unsigned i = 0; i < entries.size(); ++i) {
        const bool vertex = i < 3 || i >= textureBinding + pixelSlots;
        entries[i] = {i, i < textureBinding ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER :
                                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                      1, vertex ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    }
    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    if (auto command = frames->pushDescriptors()) {
        VkPhysicalDevicePushDescriptorPropertiesKHR caps{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR};
        VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        properties.pNext = &caps;
        vkGetPhysicalDeviceProperties2(physical, &properties);
        if (caps.maxPushDescriptors >= entries.size()) {
            push = command;
            info.flags |= VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
        }
    }
    if (trace) std::fprintf(stderr, "dao-vk descriptors=%s\n", push ? "push" : "sets");
    info.bindingCount = entries.size();
    info.pBindings = entries.data();
    check(vkCreateDescriptorSetLayout(device, &info, nullptr, &descriptors), "Shader bindings");
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 1;
    pi.pSetLayouts = &descriptors;
    check(vkCreatePipelineLayout(device, &pi, nullptr, &layout), "Campaign pipeline layout");
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    const auto bytes = store::load(frames->properties());
    if (!bytes.empty()) {
        ci.initialDataSize = bytes.size();
        ci.pInitialData = bytes.data();
        if (vkCreatePipelineCache(device, &ci, nullptr, &cache) == VK_SUCCESS) {
            if (trace) std::fprintf(stderr, "dao-vk pipeline cache loaded %zu bytes\n", bytes.size());
            return;
        }
        // A valid header need not imply a usable driver-specific body.
        cache = VK_NULL_HANDLE;
        ci.initialDataSize = 0;
        ci.pInitialData = nullptr;
    }
    check(vkCreatePipelineCache(device, &ci, nullptr, &cache), "Campaign pipeline cache");
}

namespace {
void savePipelineCache(VkDevice device, VkPipelineCache cache, const VkPhysicalDeviceProperties &gpu)
{
    std::size_t size = 0;
    if (!cache || vkGetPipelineCacheData(device, cache, &size, nullptr) != VK_SUCCESS ||
        size <= sizeof(VkPipelineCacheHeaderVersionOne) || size > store::limit) return;
    try {
        store::Blob bytes(size);
        if (vkGetPipelineCacheData(device, cache, &size, bytes.data()) == VK_SUCCESS && size == bytes.size() &&
            store::save(gpu, bytes))
            std::fprintf(stderr, "dao-vk pipeline cache saved %zu bytes\n", size);
    } catch (const std::bad_alloc &) {} // Optional.
}
} // namespace

void Campaign::Impl::releasePipelines()
{
    compiler.stop();
    for (auto &it : pipelines) vkDestroyPipeline(device, it.second.handle, nullptr);
    for (auto &it : modules) vkDestroyShaderModule(device, it.second, nullptr);
    for (auto &it : samplers) vkDestroySampler(device, it.second, nullptr);
    if (!pipelines.empty()) savePipelineCache(device, cache, frames->properties());
    vkDestroyPipelineCache(device, cache, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
    vkDestroyDescriptorSetLayout(device, descriptors, nullptr);
}

VkDescriptorSet Campaign::Impl::allocateSet()
{
    // A slot's fence has retired before nextSet is reset. Keep the sets
    // and overwrite every binding used by the new draw before binding it.
    // Never update a set twice in the same recording.
    constexpr unsigned maxSets = 512;
    if (slot->nextSet == slot->sets.size()) {
        VkDescriptorPoolSize sizes[]{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, textureBinding * maxSets},
                                      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, textureSlots * maxSets}};
        VkDescriptorPoolCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        ci.maxSets = maxSets;
        ci.poolSizeCount = 2;
        ci.pPoolSizes = sizes;
        VkDescriptorPool pool{};
        check(vkCreateDescriptorPool(device, &ci, nullptr, &pool), "Campaign descriptor pool");
        slot->pools.push_back(pool);
        std::array<VkDescriptorSetLayout, maxSets> layouts;
        layouts.fill(descriptors);
        std::array<VkDescriptorSet, maxSets> batch;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = pool;
        ai.descriptorSetCount = maxSets;
        ai.pSetLayouts = layouts.data();
        check(vkAllocateDescriptorSets(device, &ai, batch.data()), "Campaign descriptors");
        slot->sets.insert(slot->sets.end(), batch.begin(), batch.end());
    }
    return slot->sets[slot->nextSet++];
}

VkSampler Campaign::Impl::sampler(unsigned index, const Sampling &state, unsigned lod, bool shadow)
{
    auto &last = lastSamplers[index];
    if (last.handle && last.lod == lod && last.shadow == shadow && last.state.data == state.data)
        return last.handle;
    Key key(state.data.begin(), state.data.end());
    key.push_back(lod);
    key.push_back(shadow);
    auto &out = samplers[key];
    if (out) {
        last = {state, lod, shadow, out};
        return out;
    }
    VkSamplerCreateInfo ci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    ci.addressModeU = address(state[D3DSAMP_ADDRESSU]);
    ci.addressModeV = address(state[D3DSAMP_ADDRESSV]);
    ci.addressModeW = address(state[D3DSAMP_ADDRESSW]);
    ci.minFilter = state[D3DSAMP_MINFILTER] >= D3DTEXF_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.magFilter = state[D3DSAMP_MAGFILTER] >= D3DTEXF_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.mipmapMode = state[D3DSAMP_MIPFILTER] == D3DTEXF_LINEAR ?
        VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.minLod = float(std::max<DWORD>(lod, state[D3DSAMP_MAXMIPLEVEL]));
    ci.maxLod = state[D3DSAMP_MIPFILTER] == D3DTEXF_NONE ? ci.minLod : std::max(ci.minLod, 16.0f);
    ci.mipLodBias = std::clamp(value(state[D3DSAMP_MIPMAPLODBIAS]), -limits.maxSamplerLodBias, limits.maxSamplerLodBias);
    ci.anisotropyEnable = features.samplerAnisotropy && state[D3DSAMP_MINFILTER] == D3DTEXF_ANISOTROPIC;
    ci.maxAnisotropy = std::clamp(float(state[D3DSAMP_MAXANISOTROPY]), 1.0f, limits.maxSamplerAnisotropy);
    ci.compareEnable = shadow;
    ci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    auto border = state[D3DSAMP_BORDERCOLOR];
    ci.borderColor = border == 0xffffffff ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE :
                     border >> 24 ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    check(vkCreateSampler(device, &ci, nullptr, &out), "Campaign sampler");
    last = {state, lod, shadow, out};
    return out;
}

VkShaderModule Campaign::Impl::shader(const Program &program, const Program *fragment, ShaderOptions options,
                                      DepthTests tests)
{
    Key key{program.id, fragment ? fragment->id : 0u, options.shadows, options.alphaFunction, options.alphaReference,
            options.colors, unsigned(tests)};
    auto &out = modules[key];
    if (out) return out;
    const auto started = std::chrono::steady_clock::now();
    auto binary = program.compile(fragment, options);
    static double spent = 0;
    static unsigned count = 0;
    spent += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    if (++count % 100 == 0)
        std::fprintf(stderr, "dao-vk translated %u shaders in %.0f ms\n", count, spent);
    enableEarlyDepth(binary, tests);
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = binary.size() * sizeof(std::uint32_t);
    info.pCode = binary.data();
    check(vkCreateShaderModule(device, &info, nullptr, &out), "Campaign shader");
    return out;
}

const Pipeline &Campaign::Impl::pipeline(const State &s, const Program &vertex, const Batch &b,
                                        const TargetSet &targets,
                                        std::uint32_t shadows, const std::array<unsigned, 16> &strides)
{
    const auto &r = s.rs;
    std::array<VkFormat, 4> colors{};
    for (unsigned i = 0; i < targets.count; ++i) {
        if (!targets.colors[i]) continue;
        const auto &fmt = targets.colors[i].texture->pixel;
        colors[i] = targets.srgb && fmt.srgb ? fmt.srgb : fmt.format;
    }
    const auto depth = targets.depth ? targets.depth.texture->pixel.format : VK_FORMAT_UNDEFINED;
    // Compare the fixed part in place. Most draws reuse a pipeline and
    // never need a vector containing the resolved vertex attributes.
    const std::uint32_t fixed[]{
        vertex.id, s.fragment ? s.fragment->id : 0u, unsigned(b.topology), shadows,
        targets.count, colors[0], colors[1], colors[2], colors[3], unsigned(depth),
        r[D3DRS_FILLMODE], r[D3DRS_CULLMODE], r[D3DRS_ZENABLE],
        r[D3DRS_ZWRITEENABLE], r[D3DRS_ZFUNC], r[D3DRS_ALPHATESTENABLE],
        r[D3DRS_ALPHAREF], r[D3DRS_ALPHAFUNC], r[D3DRS_ALPHABLENDENABLE],
        r[D3DRS_BLENDOP], r[D3DRS_SRCBLEND], r[D3DRS_DESTBLEND],
        r[D3DRS_SEPARATEALPHABLENDENABLE], r[D3DRS_BLENDOPALPHA], r[D3DRS_SRCBLENDALPHA],
        r[D3DRS_DESTBLENDALPHA], r[D3DRS_COLORWRITEENABLE], r[D3DRS_COLORWRITEENABLE1],
        r[D3DRS_COLORWRITEENABLE2], r[D3DRS_COLORWRITEENABLE3], r[D3DRS_STENCILENABLE],
        r[D3DRS_STENCILFUNC], r[D3DRS_STENCILFAIL], r[D3DRS_STENCILZFAIL],
        r[D3DRS_STENCILPASS], r[D3DRS_STENCILMASK], r[D3DRS_STENCILWRITEMASK],
        r[D3DRS_TWOSIDEDSTENCILMODE], r[D3DRS_CCW_STENCILFUNC], r[D3DRS_CCW_STENCILFAIL],
        r[D3DRS_CCW_STENCILZFAIL], r[D3DRS_CCW_STENCILPASS], r[D3DRS_DEPTHBIAS],
        r[D3DRS_SLOPESCALEDEPTHBIAS]};

    // Hash only for placement. Verify all state, including the declaration
    // contents (the game can release a layout and reuse its address).
    unsigned instanced = 0;
    for (unsigned i = 0; i < strides.size(); ++i)
        if (s.streams[i].frequency & D3DSTREAMSOURCE_INSTANCEDATA) instanced |= 1u << i;
    unsigned hash = (vertex.id * 31 + fixed[1]) * 31 + strides[0];
    hash = (hash * 31 + r[D3DRS_CULLMODE]) * 31 + r[D3DRS_ALPHAREF];
    hash = (hash * 31 + r[D3DRS_ALPHABLENDENABLE]) * 31 + r[D3DRS_ZWRITEENABLE];
    auto &entry = recent[hash % recent.size()];
    const auto &elements = *s.elements;
    if (entry.pipeline && std::equal(std::begin(fixed), std::end(fixed), entry.state.begin(), entry.state.end()) &&
        entry.strides == strides && entry.instanced == instanced &&
        entry.elements.size() == elements.size() &&
        (elements.empty() || !std::memcmp(entry.elements.data(), elements.data(),
                                          elements.size() * sizeof(D3DVERTEXELEMENT9))))
        return *entry.pipeline;
    entry.pipeline = nullptr;
    auto &key = pipelineKey;
    key.assign(std::begin(fixed), std::end(fixed));
    entry.state = key;
    entry.strides = strides;
    entry.instanced = instanced;
    entry.elements = elements;

    std::array<VkVertexInputAttributeDescription, 16> attributes{};
    // At most 16 shader inputs are in use. Map them to dense Vulkan
    // bindings, even if the game skipped streams or omitted a semantic.
    // The synthetic default value must also fit on 16-binding devices.
    std::array<VkVertexInputBindingDescription, 16> bindings{};
    std::array<std::uint8_t, 16> streams{};
    std::array<unsigned, 17> bindingFor{};
    bindingFor.fill(UINT32_MAX);
    unsigned attributeCount = 0, bindingCount = 0;
    const auto &inputs = vertex.signature.input;
    require(inputs.element_count <= attributes.size(), "Too many shader inputs");
    for (unsigned i = 0; i < inputs.element_count; ++i) {
        const auto &v = inputs.elements[i];
        auto *element = attribute(*s.elements, v);
        unsigned stream = element ? element->Stream : 16;
        require(!element || stream < s.streams.size(), "Invalid vertex stream");
        auto format = element ? vertexFormat(element->Type) : VK_FORMAT_R32G32B32A32_SFLOAT;
        unsigned offset = element ? element->Offset : 0;
        const auto stride = stream == 16 ? 0u : strides[stream];
        bool instance = stream != 16 && (s.streams[stream].frequency & D3DSTREAMSOURCE_INSTANCEDATA);
        key.insert(key.end(), {stream, unsigned(format), offset, stride, unsigned(instance)});
        auto &binding = bindingFor[stream];
        if (binding == UINT32_MAX) {
            binding = bindingCount++;
            streams[binding] = std::uint8_t(stream);
            bindings[binding] = {binding, stride, instance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
        }
        attributes[attributeCount++] = {v.register_index, binding, format, offset};
    }
    auto &out = pipelines[key];
    if (out.requested) {
        entry.pipeline = &out;
        return out;
    }
    out.streams = streams;
    out.bindingCount = bindingCount;
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].pName = "main";
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = shader(vertex, s.fragment, {shadows >> pixelSlots});
    if (s.fragment) {
        ShaderOptions options{};
        options.shadows = shadows & 65535;
        for (unsigned i = 1; i < targets.colors.size(); ++i)
            if (!targets.colors[i]) options.colors &= ~(1u << i);
        if (r[D3DRS_ALPHATESTENABLE]) {
            options.alphaFunction = std::clamp<DWORD>(r[D3DRS_ALPHAFUNC], 1, 8);
            options.alphaReference = r[D3DRS_ALPHAREF] & 255;
        }
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].pName = "main";
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        // A stencil operation may have side effects even on a failed
        // depth test. Leave those passes to the ordinary shader path.
        static const bool allowEarly = [] {
            const char *value = std::getenv("DAO_VK_EARLY_DEPTH");
            return !value || std::strcmp(value, "0");
        }();
        DepthTests tests = DepthTests::automatic;
        if (allowEarly && targets.depth && r[D3DRS_ZENABLE] && !r[D3DRS_STENCILENABLE])
            tests = r[D3DRS_ZWRITEENABLE] ? DepthTests::write : DepthTests::readOnly;
        stages[1].module = shader(*s.fragment, nullptr, options, tests);
    }
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = bindingCount;
    input.pVertexBindingDescriptions = bindings.data();
    input.vertexAttributeDescriptionCount = attributeCount;
    input.pVertexAttributeDescriptions = attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = topology(b.topology);
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.lineWidth = 1;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.cullMode = r[D3DRS_CULLMODE] == D3DCULL_CCW ? VK_CULL_MODE_BACK_BIT :
                      r[D3DRS_CULLMODE] == D3DCULL_CW ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE;
    if (features.fillModeNonSolid && r[D3DRS_FILLMODE] == D3DFILL_WIREFRAME) raster.polygonMode = VK_POLYGON_MODE_LINE;
    raster.depthBiasEnable = r[D3DRS_DEPTHBIAS] || r[D3DRS_SLOPESCALEDEPTHBIAS];
    raster.depthBiasConstantFactor = value(r[D3DRS_DEPTHBIAS]) * 16777216.f;
    raster.depthBiasSlopeFactor = value(r[D3DRS_SLOPESCALEDEPTHBIAS]);
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = targets.depth && r[D3DRS_ZENABLE];
    ds.depthWriteEnable = ds.depthTestEnable && r[D3DRS_ZWRITEENABLE];
    ds.depthCompareOp = compare(r[D3DRS_ZFUNC]);
    const bool hasStencil = targets.depth && targets.depth.texture->pixel.stencil();
    ds.stencilTestEnable = hasStencil && r[D3DRS_STENCILENABLE];
    ds.front = {stencil(r[D3DRS_STENCILFAIL]), stencil(r[D3DRS_STENCILPASS]), stencil(r[D3DRS_STENCILZFAIL]),
                compare(r[D3DRS_STENCILFUNC]), r[D3DRS_STENCILMASK], r[D3DRS_STENCILWRITEMASK], 0};
    ds.back = ds.front;
    if (r[D3DRS_TWOSIDEDSTENCILMODE]) {
        ds.back.failOp = stencil(r[D3DRS_CCW_STENCILFAIL]);
        ds.back.passOp = stencil(r[D3DRS_CCW_STENCILPASS]);
        ds.back.depthFailOp = stencil(r[D3DRS_CCW_STENCILZFAIL]);
        ds.back.compareOp = compare(r[D3DRS_CCW_STENCILFUNC]);
    }
    const bool separate = r[D3DRS_SEPARATEALPHABLENDENABLE];
    std::array<VkPipelineColorBlendAttachmentState, 4> blends{};
    constexpr D3DRENDERSTATETYPE masks[]{D3DRS_COLORWRITEENABLE, D3DRS_COLORWRITEENABLE1,
                                         D3DRS_COLORWRITEENABLE2, D3DRS_COLORWRITEENABLE3};
    for (unsigned i = 0; i < targets.count; ++i) {
        auto &a = blends[i];
        a.colorWriteMask = s.fragment && targets.colors[i] ? (r[masks[i]] & 15) : 0;
        a.blendEnable = targets.colors[i] && r[D3DRS_ALPHABLENDENABLE] != 0;
        a.srcColorBlendFactor = factor(r[D3DRS_SRCBLEND], false);
        a.dstColorBlendFactor = factor(r[D3DRS_DESTBLEND], false);
        a.colorBlendOp = blend(r[D3DRS_BLENDOP]);
        a.srcAlphaBlendFactor = factor(r[separate ? D3DRS_SRCBLENDALPHA : D3DRS_SRCBLEND], true);
        a.dstAlphaBlendFactor = factor(r[separate ? D3DRS_DESTBLENDALPHA : D3DRS_DESTBLEND], true);
        a.alphaBlendOp = blend(r[separate ? D3DRS_BLENDOPALPHA : D3DRS_BLENDOP]);
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = targets.count;
    cb.pAttachments = blends.data();
    VkDynamicState dynamic[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                             VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_BLEND_CONSTANTS};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = std::size(dynamic);
    dyn.pDynamicStates = dynamic;
    VkPipelineRenderingCreateInfo renderingInfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    renderingInfo.colorAttachmentCount = targets.count;
    renderingInfo.pColorAttachmentFormats = colors.data();
    renderingInfo.depthAttachmentFormat = depth;
    renderingInfo.stencilAttachmentFormat = hasStencil ? depth : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &renderingInfo};
    pi.stageCount = s.fragment ? 2 : 1;
    pi.pStages = stages;
    pi.pVertexInputState = &input;
    pi.pInputAssemblyState = &assembly;
    pi.pViewportState = &viewport;
    pi.pRasterizationState = &raster;
    pi.pMultisampleState = &samples;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dyn;
    pi.layout = layout;
    // Everything above lives on this stack, so the build takes copies and
    // points the creation info at them.
    auto build = [=, device = device, cache = cache, gpu = frames->properties(), number = pipelines.size(),
                  target = &out]() mutable {
        input.pVertexBindingDescriptions = bindings.data();
        input.pVertexAttributeDescriptions = attributes.data();
        cb.pAttachments = blends.data();
        dyn.pDynamicStates = dynamic;
        renderingInfo.pColorAttachmentFormats = colors.data();
        pi.pNext = &renderingInfo;
        pi.pStages = stages;
        pi.pVertexInputState = &input;
        pi.pInputAssemblyState = &assembly;
        pi.pViewportState = &viewport;
        pi.pRasterizationState = &raster;
        pi.pMultisampleState = &samples;
        pi.pDepthStencilState = &ds;
        pi.pColorBlendState = &cb;
        pi.pDynamicState = &dyn;
        VkPipeline handle{};
        const auto started = std::chrono::steady_clock::now();
        const auto result = vkCreateGraphicsPipelines(device, cache, 1, &pi, nullptr, &handle);
        const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - started;
        if (result != VK_SUCCESS) {
            std::fprintf(stderr, "dao-vk pipeline %zu failed: %d\n", number, int(result));
            return;
        }
        target->handle.store(handle, std::memory_order_release);
        if (took.count() > 250)
            std::fprintf(stderr, "dao-vk pipeline %zu took %.0f ms\n", number, took.count());
        // A game that is closed or crashes never reaches teardown. Save after
        // every two seconds of compiling so that work is not repeated.
        static std::mutex saving;
        static double unsaved = 0, total = 0;
        std::lock_guard<std::mutex> lock(saving);
        total += took.count();
        unsaved += took.count();
        if (number % 100 == 0)
            std::fprintf(stderr, "dao-vk built %zu pipelines, %.0f ms of compiling\n", number, total);
        if (unsaved > 2000) {
            unsaved = 0;
            savePipelineCache(device, cache, gpu);
        }
    };
    // Frame comparisons need every draw present, so elsewhere it is opt-in.
    static const bool background = [] {
        const char *choice = std::getenv("DAO_VK_ASYNC");
#ifdef _WIN32
        return !choice || std::strcmp(choice, "0");
#else
        return choice && !std::strcmp(choice, "1");
#endif
    }();
    out.requested = true;
    if (background) compiler.post(std::move(build));
    else {
        build();
        require(out.handle.load() != VK_NULL_HANDLE, "Campaign pipeline");
    }
    entry.pipeline = &out;
    return out;
}

} // namespace dao::gfx::game
