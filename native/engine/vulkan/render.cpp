#include "backend.h"

#include <cstdlib>
#include <cstring>
#include <inttypes.h>

namespace dao::gfx::game {
namespace {
std::array<float, 4> unpack(DWORD argb)
{
    return {((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f,
            (argb & 255) / 255.f, (argb >> 24) / 255.f};
}

unsigned vertexCount(const Batch &b)
{
    switch (b.topology) {
    case D3DPT_POINTLIST: return b.primitives;
    case D3DPT_LINELIST: return b.primitives * 2;
    case D3DPT_LINESTRIP: return b.primitives + 1;
    case D3DPT_TRIANGLELIST: return b.primitives * 3;
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN: return b.primitives + 2;
    default: throw std::runtime_error("Unknown primitive type");
    }
}

VkRect2D clipped(const D3DVIEWPORT9 &v, VkExtent2D extent, const RECT *clip)
{
    int x = v.X, y = v.Y, right = std::min<std::uint32_t>(v.X + v.Width, extent.width),
        bottom = std::min<std::uint32_t>(v.Y + v.Height, extent.height);
    if (clip) {
        x = std::max<int>(x, clip->left);
        y = std::max<int>(y, clip->top);
        right = std::min<int>(right, clip->right);
        bottom = std::min<int>(bottom, clip->bottom);
    }
    return {{x, y}, {unsigned(std::max(0, right - x)), unsigned(std::max(0, bottom - y))}};
}

void report(std::uint64_t frame, const FrameStats &stats, const char *kind)
{
    std::fprintf(stderr, "dao-vk %s=%" PRIu64 " draws=%" PRIu64 " triangles=%" PRIu64
                 " skin=%" PRIu64 " instanced=%" PRIu64 " overlays=%" PRIu64
                 " uploaded=%" PRIu64 " passes=%" PRIu64 " skipped=%" PRIu64 "\n",
                 kind, frame, stats.draws, stats.triangles, stats.skinned, stats.instanced,
                 stats.screen, stats.uploaded, stats.passes, stats.skipped);
}
} // namespace

State::State()
{
    rs[D3DRS_ZENABLE] = rs[D3DRS_ZWRITEENABLE] = TRUE;
    rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
    rs[D3DRS_CULLMODE] = D3DCULL_CCW;
    rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
    rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
    rs[D3DRS_COLORWRITEENABLE] = rs[D3DRS_COLORWRITEENABLE1] =
        rs[D3DRS_COLORWRITEENABLE2] = rs[D3DRS_COLORWRITEENABLE3] = 15;
    rs[D3DRS_SRCBLEND] = rs[D3DRS_SRCBLENDALPHA] = D3DBLEND_ONE;
    rs[D3DRS_DESTBLEND] = rs[D3DRS_DESTBLENDALPHA] = D3DBLEND_ZERO;
    rs[D3DRS_BLENDOP] = rs[D3DRS_BLENDOPALPHA] = D3DBLENDOP_ADD;
    rs[D3DRS_STENCILMASK] = rs[D3DRS_STENCILWRITEMASK] = rs[D3DRS_BLENDFACTOR] = ~0u;
    rs[D3DRS_STENCILFAIL] = rs[D3DRS_STENCILZFAIL] = rs[D3DRS_STENCILPASS] =
        rs[D3DRS_CCW_STENCILFAIL] = rs[D3DRS_CCW_STENCILZFAIL] = rs[D3DRS_CCW_STENCILPASS] = D3DSTENCILOP_KEEP;
    rs[D3DRS_STENCILFUNC] = rs[D3DRS_CCW_STENCILFUNC] = D3DCMP_ALWAYS;
    for (auto &s : samplers) {
        s[D3DSAMP_ADDRESSU] = s[D3DSAMP_ADDRESSV] = s[D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
        s[D3DSAMP_MAGFILTER] = s[D3DSAMP_MINFILTER] = D3DTEXF_POINT;
        s[D3DSAMP_MAXANISOTROPY] = 1;
    }
}

void Scratch::reset()
{
    active.clear();
    uniforms = {};
    used = upload = nextSet = 0;
}

Campaign::Impl::Impl(unsigned w, unsigned h, SDL_Window *window, bool vsync)
    : frames(std::make_shared<VulkanFrames>(w, h, window, vsync)), device(frames->device()),
      physical(frames->physical()), limits(frames->properties().limits), features(frames->features())
{
    trace = std::getenv("DAO_VK_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "dao-vk direct Vulkan on %s (%ux%u)\n", frames->properties().deviceName, w, h);
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(physical, depthStencil, &props);
    if (!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))
        depthStencil = VK_FORMAT_D32_SFLOAT_S8_UINT;
    try { createLayouts(); }
    catch (...) { releasePipelines(); throw; }
}

Campaign::Impl::~Impl()
{
    endPass();
    try { frames->drain(); }
    catch (const std::exception &e) { std::fprintf(stderr, "dao-vk drain: %s\n", e.what()); }
    for (auto &s : scratch) for (auto pool : s.pools) vkDestroyDescriptorPool(device, pool, nullptr);
    releasePipelines();
    if (trace) report(frame, totals, "total");
}

void Campaign::Impl::start()
{
    if (cmd) return;
    auto next = frames->begin();
    slot = &scratch.at(next.index);
    slot->reset();
    ++recording;
    cmd = next.commands;
    bound = VK_NULL_HANDLE;
    indexBuffer = VK_NULL_HANDLE;
    pushedImages = {};
}

void Campaign::Impl::endPass()
{
    if (rendering) vkCmdEndRendering(cmd);
    rendering = false;
    current = {};
}

void Campaign::Impl::flush()
{
    endPass();
    frames->flush();
    cmd = VK_NULL_HANDLE;
}

void Campaign::Impl::finish(View view)
{
    endPass();
    upload(*view.texture);
    barrier(view, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    frames->present(view.texture->resident->image, {view.pixels().width, view.pixels().height});
    cmd = VK_NULL_HANDLE;
    ++frame;
    if (trace) {
        if (frame <= 5 || frame % 60 == 0 || stats.skipped || (!totals.skinned && stats.skinned))
            report(frame, stats, "frame");
        totals.draws += stats.draws;
        totals.triangles += stats.triangles;
        totals.skinned += stats.skinned;
        totals.instanced += stats.instanced;
        totals.screen += stats.screen;
        totals.uploaded += stats.uploaded;
        totals.passes += stats.passes;
        totals.skipped += stats.skipped;
    }
    stats = {};
}

TargetSet Campaign::Impl::targets(const State &s, bool srgb)
{
    TargetSet result{srgb, s.colors, s.depth};
    result.extent = {limits.maxFramebufferWidth, limits.maxFramebufferHeight};
    auto include = [&](View v) {
        result.extent.width = std::min(result.extent.width, v.pixels().width);
        result.extent.height = std::min(result.extent.height, v.pixels().height);
        if (!v.texture->resident) image(*v.texture);
    };
    for (unsigned i = 0; i < s.colors.size(); ++i) {
        if (!s.colors[i]) continue;
        result.count = i + 1;
        include(s.colors[i]);
    }
    if (s.depth) include(s.depth);
    require(result.count || s.depth, "Missing render target");
    return result;
}

void Campaign::Impl::beginPass(const TargetSet &targets)
{
    if (rendering && current == targets) return;
    endPass();
    auto attachment = [&](View view, VkImageLayout layout, bool srgb) {
        VkRenderingAttachmentInfo out{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        if (view) {
            upload(*view.texture);
            auto prior = view.texture->resident->layouts.at(view.level + view.layer * view.texture->levels);
            barrier(view, layout);
            out.imageView = imageView(view, true, srgb);
            out.imageLayout = layout;
            out.loadOp = prior == VK_IMAGE_LAYOUT_UNDEFINED ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD;
            out.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            view.pixels().written = true;
        }
        return out;
    };
    std::array<VkRenderingAttachmentInfo, 4> colors{};
    for (unsigned i = 0; i < targets.count; ++i)
        colors[i] = attachment(targets.colors[i], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, targets.srgb);
    auto depth = attachment(targets.depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, false);
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = targets.extent;
    info.layerCount = 1;
    info.colorAttachmentCount = targets.count;
    info.pColorAttachments = colors.data();
    if (targets.depth) {
        info.pDepthAttachment = &depth;
        if (targets.depth.texture->pixel.stencil()) info.pStencilAttachment = &depth;
    }
    vkCmdBeginRendering(cmd, &info);
    ++stats.passes;
    current = targets;
    rendering = true;
}

void Campaign::Impl::clear(const State &s, DWORD flags, DWORD color, float depth, DWORD stencil,
                           unsigned count, const D3DRECT *rectangles)
{
    start();
    const auto ts = targets(s);
    VkClearAttachment clear[5]{};
    unsigned n = 0;
    if (flags & D3DCLEAR_TARGET) {
        const auto rgba = unpack(color);
        for (unsigned i = 0; i < ts.count; ++i) {
            if (!ts.colors[i]) continue;
            auto &a = clear[n++];
            a.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            a.colorAttachment = i;
            std::copy(rgba.begin(), rgba.end(), a.clearValue.color.float32);
        }
    }
    if (ts.depth) {
        auto &a = clear[n];
        if (flags & D3DCLEAR_ZBUFFER) a.aspectMask |= VK_IMAGE_ASPECT_DEPTH_BIT;
        if ((flags & D3DCLEAR_STENCIL) && ts.depth.texture->pixel.stencil()) a.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
        if (a.aspectMask) { a.clearValue.depthStencil = {depth, stencil}; ++n; }
    }
    if (!n) return;
    beginPass(ts);
    for (unsigned i = 0; i < std::max(1u, count); ++i) {
        RECT r{};
        if (count) {
            const auto &in = rectangles[i];
            r = {in.x1, in.y1, in.x2, in.y2};
        }
        VkClearRect rect{clipped(s.viewport, ts.extent, count ? &r : nullptr), 0, 1};
        if (rect.rect.extent.width && rect.rect.extent.height) vkCmdClearAttachments(cmd, n, clear, 1, &rect);
    }
}

void Campaign::Impl::draw(const State &s, const Batch &b)
{
    if (!b.primitives) return;
    const bool screen = s.elements && !s.elements->empty() && s.elements->front().Usage == D3DDECLUSAGE_POSITIONT;
    if ((!screen && !s.vertex) || !s.elements) {
        if (trace && !totals.skipped && !stats.skipped) std::fprintf(stderr, "dao-vk draw without vertex program or input layout\n");
        ++stats.skipped;
        return;
    }
    start();
    const auto ts = targets(s, s.rs[D3DRS_SRGBWRITEENABLE]);
    const auto scissor = clipped(s.viewport, ts.extent, s.rs[D3DRS_SCISSORTESTENABLE] ? &s.scissor : nullptr);
    if (!scissor.extent.width || !scissor.extent.height) return;

    // Stage only registers the two shaders read. A palette can be shared by
    // multiple material draws, but each new pose must get its own storage.
    const auto set = push ? VK_NULL_HANDLE : allocateSet();
    VkDescriptorBufferInfo banks[textureBinding];
    VkDescriptorImageInfo images[textureSlots];
    VkWriteDescriptorSet writes[textureBinding + textureSlots];
    unsigned writeCount = 0;
    auto write = [&](unsigned i, VkDescriptorType type) -> VkWriteDescriptorSet & {
        auto &w = writes[writeCount++];
        w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set;
        w.dstBinding = i;
        w.descriptorCount = 1;
        w.descriptorType = type;
        return w;
    };
    auto uniforms = [&](const Program &prog, const Constants &registers, unsigned first) {
        auto bank = [&](unsigned i, const auto &data) {
            if (!(prog.constants & (1u << i))) return;
            const unsigned index = first + i;
            auto &u = slot->uniforms[index];
            const Size bytes = i == 0 ? sizeof(data[0]) * prog.floatRegisters : sizeof(data);
            if (u.bytes < bytes || u.revision != registers.revisions[i]) {
                u.slice = transient(bytes, limits.minUniformBufferOffsetAlignment, data.data());
                u.revision = registers.revisions[i];
                u.bytes = bytes;
            }
            banks[index] = {u.slice.buffer, u.slice.offset, bytes};
            write(index, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER).pBufferInfo = &banks[index];
        };
        bank(0, registers.floats);
        bank(1, registers.integers);
        bank(2, registers.booleans);
    };
    const Program &vertex = screen ? screenVertex() : *s.vertex;
    if (screen) {
        // Screen space has its own two registers. The next 3D draw can
        // still reuse the original vertex constants and palette.
        const auto &v = s.viewport;
        const float x = 2.0f / v.Width, y = -2.0f / v.Height;
        const float z = v.MaxZ == v.MinZ ? 0.f : 1.0f / (v.MaxZ - v.MinZ);
        const float transform[]{x, y, z, 0, -1.f - v.X * x, 1.f - v.Y * y, -v.MinZ * z, 1};
        const auto u = transient(sizeof(transform), limits.minUniformBufferOffsetAlignment, transform);
        banks[0] = {u.buffer, u.offset, sizeof(transform)};
        write(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER).pBufferInfo = &banks[0];
    } else {
        uniforms(vertex, s.vs, 0);
    }
    if (s.fragment) uniforms(*s.fragment, s.ps, 3);

    const auto firstTexture = writeCount;
    std::uint32_t shadows = 0;
    for (unsigned i = 0; i < textureSlots; ++i) {
        auto kind = i >= pixelSlots ? vertex.textures[i - pixelSlots]
                  : s.fragment ? s.fragment->textures[i] : Dimension::none;
        if (kind == Dimension::none) continue;
        auto *t = s.textures[i];
        // Null textures read as opaque black. Never create an illegal
        // framebuffer feedback loop when a previous pass left a slot bound.
        if (!t || t->type != kind || ts.depth.texture == t ||
            std::any_of(ts.colors.begin(), ts.colors.end(), [t](View v) { return v.texture == t; }))
            t = &fallback(kind);
        // Revisit storage after a CPU write or a new recording, even if the
        // sampled view and sampler end up unchanged.
        if (t->needsUpload || !t->resident || t->resident->recording != recording)
            upload(*t);
        auto &image = *t->resident;
        if (!image.sampled) {
            for (unsigned layer = 0; layer < t->layers; ++layer)
                for (unsigned level = 0; level < t->levels; ++level)
                    if (image.layouts[level + t->levels * layer] != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                        barrier({t, level, layer}, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            image.sampled = true;
        }
        const auto &settings = s.samplers[i];
        bool compare = t->pixel.depth() && unsigned(t->format) != MAKEFOURCC('I','N','T','Z');
        if (compare) shadows |= 1u << i;
        const bool srgb = settings[D3DSAMP_SRGBTEXTURE] && t->pixel.srgb;
        auto &view = image.sampledViews[srgb];
        if (!view) view = imageView({t}, false, srgb);
        const auto handle = sampler(i, settings, t->lod, compare);
        // A push updates just the named bindings. Allocated descriptor sets
        // still need every binding that this draw can read.
        if (push && pushedImages[i].imageView == view && pushedImages[i].sampler == handle) continue;
        images[i] = {handle, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        write(textureBinding + i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER).pImageInfo = &images[i];
    }
    if (!push && writeCount) vkUpdateDescriptorSets(device, writeCount, writes, 0, nullptr);

    const auto count = vertexCount(b);
    unsigned instances = 1;
    if (b.indexed && !b.verticesUP && (s.streams[0].frequency & D3DSTREAMSOURCE_INDEXEDDATA))
        instances = s.streams[0].frequency & 0x3fffffffu;
    std::array<unsigned, 16> strides{};
    for (unsigned i = 0; i < strides.size(); ++i) strides[i] = s.streams[i].stride;
    if (b.verticesUP) strides[0] = b.strideUP;
    const auto &pipe = pipeline(s, vertex, b, ts, shadows, strides);
    const VkPipeline ready = pipe.handle.load(std::memory_order_acquire);
    if (!ready) {
        ++stats.skipped; // Still compiling.
        return;
    }
    const auto first = std::int64_t(b.base) + b.minimum;
    require(first >= 0, "Negative vertex range");
    // Bind the dense set of input streams together, retaining each
    // slice's bounds even when several streams share the same GPU page.
    std::array<VkBuffer, 16> buffers;
    std::array<Size, 16> offsets, lengths;
    for (unsigned binding = 0; binding < pipe.bindingCount; ++binding) {
        const unsigned i = pipe.streams[binding];
        Slice data;
        Size length = 0;
        if (i == 16) {
            const float missing[]{0, 0, 0, 1};
            length = sizeof(missing);
            data = transient(length, 16, missing);
        } else if (b.verticesUP && i == 0) {
            const auto *bytes = static_cast<const std::uint8_t *>(b.verticesUP);
            length = Size(b.indexed ? b.vertices : count) * b.strideUP;
            data = transient(length, 16, bytes + first * b.strideUP);
        } else {
            auto &v = s.streams[i];
            require(v.buffer != nullptr, "Missing vertex stream");
            bool perInstance = v.frequency & D3DSTREAMSOURCE_INSTANCEDATA;
            auto startByte = v.offset + (perInstance ? 0 : Size(first) * v.stride);
            auto vertices = perInstance ? instances : b.indexed ? b.vertices : count;
            require(startByte < v.buffer->bytes.size(), "Invalid first vertex");
            auto available = v.buffer->bytes.size() - startByte;
            length = v.stride ? std::min(available, Size(vertices) * v.stride) : available;
            data = mesh(*v.buffer, startByte, length);
        }
        buffers[binding] = data.buffer;
        offsets[binding] = data.offset;
        lengths[binding] = length;
    }
    if (pipe.bindingCount)
        vkCmdBindVertexBuffers2(cmd, 0, pipe.bindingCount, buffers.data(), offsets.data(), lengths.data(), nullptr);
    std::uint32_t firstIndex = 0;
    if (b.indexed) {
        const bool wide = (b.indicesUP ? b.formatUP : s.indexFormat) == D3DFMT_INDEX32;
        const unsigned size = wide ? 4 : 2;
        require(b.indicesUP || s.indices, "Missing index buffer");
        const auto data = b.indicesUP ? transient(Size(count) * size, 4, b.indicesUP)
                                      : mesh(*s.indices, Size(b.startIndex) * size, Size(count) * size);
        // Neighbouring meshes frequently share a page. Select the slice
        // with firstIndex so a new offset alone doesn't require a rebind.
        // Retain the exact byte offset if the range cannot fit in 32 bits.
        const auto type = wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
        require(data.offset % size == 0, "Misaligned index slice");
        const auto index = data.offset / size;
        const Size base = index <= UINT32_MAX - count ? 0 : data.offset;
        firstIndex = base ? 0 : static_cast<std::uint32_t>(index);
        if (indexBuffer != data.buffer || indexType != type || indexBase != base) {
            vkCmdBindIndexBuffer(cmd, data.buffer, base, type);
            indexBuffer = data.buffer;
            indexType = type;
            indexBase = base;
        }
    }
    beginPass(ts);
    const bool firstDraw = !bound;
    if (ready != bound) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ready);
        bound = ready;
    }
    // D3D9 raster coordinates use integer pixel centres and a top-left origin.
    const auto &v = s.viewport;
    const VkViewport next{v.X + .5f, v.Y + v.Height + .5f, float(v.Width), -float(v.Height), v.MinZ, v.MaxZ};
    if (firstDraw || std::memcmp(&viewport, &next, sizeof(next))) {
        viewport = next;
        vkCmdSetViewport(cmd, 0, 1, &viewport);
    }
    if (firstDraw || std::memcmp(&this->scissor, &scissor, sizeof(scissor))) {
        this->scissor = scissor;
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    }
    if (firstDraw || stencilReference != s.rs[D3DRS_STENCILREF]) {
        stencilReference = s.rs[D3DRS_STENCILREF];
        vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, stencilReference);
    }
    if (firstDraw || blendFactor != s.rs[D3DRS_BLENDFACTOR]) {
        blendFactor = s.rs[D3DRS_BLENDFACTOR];
        vkCmdSetBlendConstants(cmd, unpack(blendFactor).data());
    }
    if (push) {
        if (writeCount) push(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, writeCount, writes);
        for (unsigned i = firstTexture; i < writeCount; ++i)
            pushedImages[writes[i].dstBinding - textureBinding] = *writes[i].pImageInfo;
    } else {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
    }
    if (b.indexed) vkCmdDrawIndexed(cmd, count, instances, firstIndex, -int(b.minimum), 0);
    else vkCmdDraw(cmd, count, instances, 0, 0);

    if (trace) {
        ++stats.draws;
        if (b.topology >= D3DPT_TRIANGLELIST) stats.triangles += Size(b.primitives) * instances;
        if (instances > 1) ++stats.instanced;
        if (!s.rs[D3DRS_ZENABLE] && s.rs[D3DRS_ALPHABLENDENABLE]) ++stats.screen;
        if (std::any_of(s.elements->begin(), s.elements->end(),
                        [](auto &e) { return e.Usage == D3DDECLUSAGE_BLENDINDICES; })) ++stats.skinned;
    }
}

Campaign::Campaign(unsigned w, unsigned h, SDL_Window *window, bool vsync)
    : p(std::make_unique<Impl>(w, h, window, vsync)) {}
Campaign::~Campaign() = default;
void Campaign::draw(const State &s, const Batch &b) { p->draw(s, b); }
void Campaign::clear(const State &s, DWORD flags, DWORD color, float depth, DWORD stencil,
                     unsigned count, const D3DRECT *rects) { p->clear(s, flags, color, depth, stencil, count, rects); }
void Campaign::copy(View src, const RECT *r, View dst, const RECT *d, bool linear) { p->blit(src, r, dst, d, linear); }
void Campaign::read(View v) { p->readback(v); }
void Campaign::present(View v) { p->finish(v); }
void Campaign::resize(unsigned w, unsigned h, bool vsync) { p->flush(); p->frames->resize(w, h, vsync); }
void Campaign::generate(Texture &t) { p->upload(t); p->mipmaps(t); }
bool Campaign::supports(D3DFORMAT f, DWORD usage) const
{
    auto fmt = pixelFormat(f);
    if (!fmt.bytes) return false;
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(p->physical, fmt.stencil() ? p->depthStencil : fmt.format, &props);
    VkFormatFeatureFlags needs = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if (usage & D3DUSAGE_RENDERTARGET) needs |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
    if (usage & D3DUSAGE_DEPTHSTENCIL) needs |= VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    return (props.optimalTilingFeatures & needs) == needs;
}

} // namespace dao::gfx::game
