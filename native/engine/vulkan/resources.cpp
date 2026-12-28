#include "backend.h"

#include <cstring>
#include <limits>

namespace dao::gfx::game {
namespace {
constexpr VkImageAspectFlags color = VK_IMAGE_ASPECT_COLOR_BIT, depth = VK_IMAGE_ASPECT_DEPTH_BIT;
constexpr VkImageAspectFlags stencilDepth = depth | VK_IMAGE_ASPECT_STENCIL_BIT;
constexpr auto red = VK_COMPONENT_SWIZZLE_R, green = VK_COMPONENT_SWIZZLE_G, one = VK_COMPONENT_SWIZZLE_ONE;
constexpr VkComponentMapping luminance{red, red, red, one};
constexpr VkComponentMapping opaque{VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                                    VK_COMPONENT_SWIZZLE_IDENTITY, one};
constexpr Size MiB = 1024 * 1024;

unsigned levelsFor(unsigned dimension)
{
    unsigned n = 0;
    while (dimension) { ++n; dimension >>= 1; }
    return n;
}

VkImageSubresourceLayers layer(View view)
{
    return {view.texture->pixel.aspects, view.level, view.layer, 1};
}

VkBufferImageCopy copyRegion(View view, Size offset)
{
    auto &p = view.pixels();
    VkBufferImageCopy r{};
    r.bufferOffset = offset;
    r.imageSubresource = layer(view);
    r.imageExtent = {p.width, p.height, p.depth};
    return r;
}
} // namespace

PixelFormat pixelFormat(D3DFORMAT format)
{
    switch (static_cast<unsigned>(format)) {
    case D3DFMT_A8R8G8B8: return {VK_FORMAT_B8G8R8A8_UNORM, 4, false, color, VK_FORMAT_B8G8R8A8_SRGB};
    case D3DFMT_X8R8G8B8: return {VK_FORMAT_B8G8R8A8_UNORM, 4, false, color, VK_FORMAT_B8G8R8A8_SRGB, opaque};
    case D3DFMT_A8B8G8R8: return {VK_FORMAT_R8G8B8A8_UNORM, 4, false, color, VK_FORMAT_R8G8B8A8_SRGB};
    case D3DFMT_X8B8G8R8: return {VK_FORMAT_R8G8B8A8_UNORM, 4, false, color, VK_FORMAT_R8G8B8A8_SRGB, opaque};
    case D3DFMT_R5G6B5: return {VK_FORMAT_R5G6B5_UNORM_PACK16, 2};
    case D3DFMT_A1R5G5B5: return {VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2};
    case D3DFMT_X1R5G5B5: return {VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, false, color, VK_FORMAT_UNDEFINED, opaque};
    case D3DFMT_A4R4G4B4: return {VK_FORMAT_A4R4G4B4_UNORM_PACK16, 2};
    case D3DFMT_A2B10G10R10: return {VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4};
    case D3DFMT_A2R10G10B10: return {VK_FORMAT_A2R10G10B10_UNORM_PACK32, 4};
    case D3DFMT_L8: return {VK_FORMAT_R8_UNORM, 1, false, color, VK_FORMAT_UNDEFINED, luminance};
    case D3DFMT_L16: return {VK_FORMAT_R16_UNORM, 2, false, color, VK_FORMAT_UNDEFINED, luminance};
    case D3DFMT_A8L8: return {VK_FORMAT_R8G8_UNORM, 2, false, color, VK_FORMAT_UNDEFINED, {red, red, red, green}};
    case D3DFMT_A8: return {VK_FORMAT_R8_UNORM, 1, false, color, VK_FORMAT_UNDEFINED, {one, one, one, red}};
    case D3DFMT_G16R16: return {VK_FORMAT_R16G16_UNORM, 4};
    case D3DFMT_A16B16G16R16: return {VK_FORMAT_R16G16B16A16_UNORM, 8};
    case D3DFMT_V8U8: return {VK_FORMAT_R8G8_SNORM, 2};
    case D3DFMT_V16U16: return {VK_FORMAT_R16G16_SNORM, 4};
    case D3DFMT_Q8W8V8U8: return {VK_FORMAT_R8G8B8A8_SNORM, 4};
    case D3DFMT_Q16W16V16U16: return {VK_FORMAT_R16G16B16A16_SNORM, 8};
    case D3DFMT_R16F: return {VK_FORMAT_R16_SFLOAT, 2};
    case D3DFMT_R32F: return {VK_FORMAT_R32_SFLOAT, 4};
    case D3DFMT_G16R16F: return {VK_FORMAT_R16G16_SFLOAT, 4};
    case D3DFMT_G32R32F: return {VK_FORMAT_R32G32_SFLOAT, 8};
    case D3DFMT_A16B16G16R16F: return {VK_FORMAT_R16G16B16A16_SFLOAT, 8};
    case D3DFMT_A32B32G32R32F: return {VK_FORMAT_R32G32B32A32_SFLOAT, 16};
    case D3DFMT_DXT1: return {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8, true, color, VK_FORMAT_BC1_RGBA_SRGB_BLOCK};
    case D3DFMT_DXT2:
    case D3DFMT_DXT3: return {VK_FORMAT_BC2_UNORM_BLOCK, 16, true, color, VK_FORMAT_BC2_SRGB_BLOCK};
    case D3DFMT_DXT4:
    case D3DFMT_DXT5: return {VK_FORMAT_BC3_UNORM_BLOCK, 16, true, color, VK_FORMAT_BC3_SRGB_BLOCK};
    case MAKEFOURCC('A','T','I','1'): return {VK_FORMAT_BC4_UNORM_BLOCK, 8, true};
    case MAKEFOURCC('A','T','I','2'): return {VK_FORMAT_BC5_UNORM_BLOCK, 16, true};
    case D3DFMT_D16:
    case D3DFMT_D16_LOCKABLE: return {VK_FORMAT_D16_UNORM, 2, false, depth};
    case D3DFMT_D24X8:
    case D3DFMT_D32:
    case D3DFMT_D32F_LOCKABLE: return {VK_FORMAT_D32_SFLOAT, 4, false, depth};
    case MAKEFOURCC('I','N','T','Z'):
    case D3DFMT_D24S8:
    case D3DFMT_D24X4S4:
    case D3DFMT_D24FS8: return {VK_FORMAT_D24_UNORM_S8_UINT, 4, false, stencilDepth};
    default: return {VK_FORMAT_UNDEFINED, 0};
    }
}

void Pixels::prepare()
{
    if (bytes.empty()) bytes.resize(std::size_t(sliceBytes) * depth);
}

Texture::Texture(D3DFORMAT f, Dimension t, unsigned w, unsigned h, unsigned d,
                 unsigned mips, DWORD flags, D3DPOOL p)
    : format(f), pixel(pixelFormat(f)), type(t), usage(flags), pool(p),
      levels(mips), layers(type == Dimension::cube ? 6 : 1)
{
    require(w && w <= 16384 && h && h <= 16384 && d && d <= 2048, "Invalid texture extent");
    require(pixel.bytes != 0, "Unsupported texture format");
    const auto maxLevels = levelsFor(std::max({w, h, d}));
    if (!levels || (usage & D3DUSAGE_AUTOGENMIPMAP)) levels = maxLevels;
    require(levels <= maxLevels, "Invalid mip count");
    for (unsigned face = 0; face < layers; ++face) {
        for (unsigned i = 0; i < levels; ++i) {
            unsigned x = std::max(1u, w >> i), y = std::max(1u, h >> i), z = std::max(1u, d >> i);
            auto row = pixel.blocks(x) * pixel.bytes;
            auto slice = Size(row) * pixel.blocks(y);
            require(slice * z < (1ull << 31), "Texture too large");
            planes.push_back({x, y, z, row, static_cast<unsigned>(slice)});
        }
    }
}

Page::~Page()
{
    auto device = frames->device();
    if (mapped) vkUnmapMemory(device, memory);
    vkDestroyBuffer(device, buffer, nullptr);
    vkFreeMemory(device, memory, nullptr);
}

bool Page::reserve(Size size, Size alignment, Size &offset)
{
    std::lock_guard<std::mutex> lock(guard);
    for (auto it = free.begin(); it != free.end(); ++it) {
        const Size start = it->first, end = start + it->second;
        const Size at = alignTo(start, alignment);
        if (at + size > end) continue;
        free.erase(it);
        if (at > start) free.emplace(start, at - start);
        if (at + size != end) free.emplace(at + size, end - at - size);
        offset = at;
        return true;
    }
    return false;
}

void Page::release(Size offset, Size size)
{
    std::lock_guard<std::mutex> lock(guard);
    auto next = free.lower_bound(offset);
    if (next != free.end() && next->first == offset + size) {
        size += next->second;
        next = free.erase(next);
    }
    if (next != free.begin()) {
        auto prev = std::prev(next);
        if (prev->first + prev->second == offset) {
            prev->second += size;
            return;
        }
    }
    free.emplace_hint(next, offset, size);
}

std::shared_ptr<Page> Campaign::Impl::bufferPage(Size size, bool stream)
{
    auto page = std::make_shared<Page>();
    page->frames = frames;
    page->capacity = size;
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (stream) info.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    check(vkCreateBuffer(device, &info, nullptr, &page->buffer), "Campaign buffer");
    VkMemoryRequirements needs;
    vkGetBufferMemoryRequirements(device, page->buffer, &needs);
    page->memory = frames->allocate(needs, stream ?
        (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(vkBindBufferMemory(device, page->buffer, page->memory, 0), "Campaign buffer binding");
    if (stream) {
        void *mapped = nullptr;
        check(vkMapMemory(device, page->memory, 0, VK_WHOLE_SIZE, 0, &mapped), "Map frame data");
        page->mapped = static_cast<std::uint8_t *>(mapped);
    }
    return page;
}

// Buffer and optimal image allocations never share pages. This keeps
// bufferImageGranularity out of the allocator and avoids per-mesh allocations.
std::shared_ptr<Region> Campaign::Impl::reserve(std::vector<std::weak_ptr<Page>> &pages,
                                               VkMemoryRequirements needs, bool mesh)
{
    auto space = std::make_shared<Region>();
    space->size = needs.size;
    for (auto it = pages.begin(); it != pages.end();) {
        auto page = it->lock();
        if (!page) { it = pages.erase(it); continue; }
        ++it;
        if ((mesh || page->memoryTypes == needs.memoryTypeBits) &&
            page->reserve(needs.size, needs.alignment, space->offset)) {
            space->page = std::move(page);
            return space;
        }
    }
    const auto length = std::max(needs.size, 16 * MiB);
    auto page = mesh ? bufferPage(length, false) : std::make_shared<Page>();
    if (!mesh) {
        page->frames = frames;
        page->memoryTypes = needs.memoryTypeBits;
        auto pageNeeds = needs;
        pageNeeds.size = length;
        page->memory = frames->allocate(pageNeeds, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        page->capacity = length;
    }
    if (length > needs.size) page->free.emplace(needs.size, length - needs.size);
    pages.emplace_back(page);
    space->page = std::move(page);
    return space;
}

Slice Campaign::Impl::transient(Size length, Size alignment, const void *source)
{
    start();
    auto &pages = slot->uploads;
    Size at = alignTo(slot->used, alignment);
    while (slot->upload < pages.size() && at + length > pages[slot->upload]->capacity) {
        ++slot->upload;
        at = 0;
    }
    if (slot->upload == pages.size()) pages.push_back(bufferPage(std::max(8 * MiB, length), true));
    auto &page = *pages[slot->upload];
    slot->used = at + length;
    Slice out{page.buffer, at, page.mapped + at};
    if (source) {
        std::memcpy(out.mapped, source, length);
        stats.uploaded += length;
    }
    return out;
}

Slice Campaign::Impl::mesh(MeshBuffer &buffer, Size offset, Size bytes)
{
    require(offset <= buffer.bytes.size() && bytes <= buffer.bytes.size() - offset, "Mesh buffer range");
    if (buffer.dynamic) return transient(bytes, 16, buffer.bytes.data() + offset);
    if (!buffer.resident) {
        endPass();
        const Size n = alignTo(buffer.bytes.size(), 4);
        auto region = reserve(meshPages, {n, 16, 0}, true);
        auto stage = transient(n);
        std::memcpy(stage.mapped, buffer.bytes.data(), buffer.bytes.size());
        stats.uploaded += n;
        VkBufferCopy copy{stage.offset, region->offset, n};
        vkCmdCopyBuffer(cmd, stage.buffer, region->page->buffer, 1, &copy);
        VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.buffer = region->page->buffer;
        barrier.offset = region->offset;
        barrier.size = n;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                             0, 0, nullptr, 1, &barrier, 0, nullptr);
        buffer.resident = std::move(region);
    }
    if (buffer.resident->recording != recording) {
        slot->active.emplace_back(buffer.resident);
        buffer.resident->recording = recording;
    }
    return {buffer.resident->page->buffer, buffer.resident->offset + offset};
}

ResidentImage::~ResidentImage()
{
    if (!storage) return;
    const auto device = storage->page->frames->device();
    for (auto &entry : views) vkDestroyImageView(device, entry.second, nullptr);
    vkDestroyImage(device, image, nullptr);
}

ResidentImage &Campaign::Impl::image(Texture &texture)
{
    start();
    if (!texture.resident) {
        const auto &base = texture.plane(0);
        auto object = std::make_shared<ResidentImage>();
        object->layouts.resize(texture.planes.size(), VK_IMAGE_LAYOUT_UNDEFINED);
        if (texture.pixel.stencil()) texture.pixel.format = depthStencil;
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        if (texture.type == Dimension::cube) info.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        if (texture.pixel.srgb) info.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
        info.imageType = texture.type == Dimension::volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        info.format = texture.pixel.format;
        info.extent = {base.width, base.height, base.depth};
        info.mipLevels = texture.levels;
        info.arrayLayers = texture.layers;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (texture.attachment())
            info.usage |= texture.pixel.depth() ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                               : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        check(vkCreateImage(device, &info, nullptr, &object->image), "Campaign image");
        try {
            VkMemoryRequirements needs;
            vkGetImageMemoryRequirements(device, object->image, &needs);
            object->storage = reserve(imagePages, needs, false);
            check(vkBindImageMemory(device, object->image, object->storage->page->memory,
                                    object->storage->offset), "Bind campaign image");
        } catch (...) {
            if (!object->storage) vkDestroyImage(device, object->image, nullptr);
            throw;
        }
        texture.resident = std::move(object);
    }
    // Retain each allocation once per command buffer. A synchronous
    // readback can start a new recording even before the next present.
    if (texture.resident->recording != recording) {
        slot->active.emplace_back(texture.resident);
        texture.resident->recording = recording;
    }
    return *texture.resident;
}

VkImageView Campaign::Impl::imageView(View view, bool attachment, bool srgb)
{
    Texture &t = *view.texture;
    auto &object = image(t);
    const unsigned key = (view.level << 8) | (view.layer << 2) | (attachment ? 2 : 0) | unsigned(srgb);
    auto &result = object.views[key];
    if (result) return result;
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = object.image;
    info.format = srgb && t.pixel.srgb ? t.pixel.srgb : t.pixel.format;
    info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    VkImageAspectFlags aspects = t.pixel.aspects;
    if (!attachment) {
        if (t.type == Dimension::volume) info.viewType = VK_IMAGE_VIEW_TYPE_3D;
        if (t.type == Dimension::cube) info.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        if (t.pixel.depth()) aspects = VK_IMAGE_ASPECT_DEPTH_BIT;
        info.components = t.pixel.sample;
    }
    info.subresourceRange = {aspects, view.level, attachment ? 1u : t.levels - view.level,
                             view.layer, attachment ? 1u : t.layers};
    check(vkCreateImageView(device, &info, nullptr, &result), "Campaign image view");
    return result;
}

void Campaign::Impl::barrier(View view, VkImageLayout to)
{
    const auto &t = *view.texture;
    auto &object = image(*view.texture);
    auto &prior = object.layouts.at(view.level + t.levels * view.layer);
    if (prior == to && to == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return;
    object.sampled = false;
    endPass();
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.image = object.image;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.subresourceRange = {t.pixel.aspects, view.level, 1, view.layer, 1};
    barrier.oldLayout = prior;
    barrier.newLayout = to;
    auto access = [](VkImageLayout l, VkAccessFlags &mask) -> VkPipelineStageFlags {
        switch (l) {
        case VK_IMAGE_LAYOUT_UNDEFINED:
            mask = 0;
            return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
            mask = VK_ACCESS_TRANSFER_WRITE_BIT;
            return VK_PIPELINE_STAGE_TRANSFER_BIT;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
            mask = VK_ACCESS_TRANSFER_READ_BIT;
            return VK_PIPELINE_STAGE_TRANSFER_BIT;
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            mask = VK_ACCESS_SHADER_READ_BIT;
            return VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
            mask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        default:
            mask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        }
    };
    const auto src = access(prior, barrier.srcAccessMask);
    const auto dst = access(to, barrier.dstAccessMask);
    vkCmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    prior = to;
}

void Campaign::Impl::upload(Texture &t)
{
    auto &object = image(t);
    if (!t.needsUpload) return;
    bool generate = false;
    for (unsigned layer = 0; layer < t.layers; ++layer) {
        for (unsigned level = 0; level < t.levels; ++level) {
            View view{&t, level, layer};
            auto &p = view.pixels();
            if (!p.dirty) continue;
            require(!t.pixel.depth(), "Depth upload unsupported");
            barrier(view, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            auto stage = transient(p.bytes.size(), 16, p.bytes.data());
            const auto region = copyRegion(view, stage.offset);
            vkCmdCopyBufferToImage(cmd, stage.buffer, object.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            p.dirty = p.written = false;
            if (level == 0) generate = true;
        }
    }
    if (generate && (t.usage & D3DUSAGE_AUTOGENMIPMAP)) mipmaps(t);
    t.needsUpload = false;
}

void Campaign::Impl::mipmaps(Texture &texture)
{
    if (texture.levels < 2 || texture.pixel.depth() || texture.pixel.blocked) return;
    auto &object = image(texture);
    for (unsigned face = 0; face < texture.layers; ++face) {
        for (unsigned i = 1; i < texture.levels; ++i) {
            View src{&texture, i - 1, face}, dst{&texture, i, face};
            barrier(src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            barrier(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkImageBlit region{};
            region.srcSubresource = layer(src);
            region.dstSubresource = layer(dst);
            auto extent = [](Pixels &p) -> VkOffset3D { return {int(p.width), int(p.height), int(p.depth)}; };
            region.srcOffsets[1] = extent(src.pixels());
            region.dstOffsets[1] = extent(dst.pixels());
            vkCmdBlitImage(cmd, object.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, object.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
            dst.pixels().written = true;
        }
    }
}

void Campaign::Impl::readback(View view)
{
    auto &p = view.pixels();
    p.prepare();
    if (!p.written) return;
    require(!view.texture->pixel.depth(), "No depth readback");
    barrier(view, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    auto out = transient(p.bytes.size());
    const auto copy = copyRegion(view, out.offset);
    vkCmdCopyImageToBuffer(cmd, view.texture->resident->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           out.buffer, 1, &copy);
    VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                         1, &host, 0, nullptr, 0, nullptr);
    flush();
    std::memcpy(p.bytes.data(), out.mapped, p.bytes.size());
    p.written = false;
}

void Campaign::Impl::blit(View source, const RECT *src, View dest, const RECT *dst, bool linear)
{
    require(source && dest && !(source == dest), "Invalid surface copy");
    auto &from = source.pixels();
    auto &to = dest.pixels();
    auto bounds = [](VkOffset3D (&ends)[2], Pixels &p, const RECT *rect) {
        if (!rect) { ends[1] = {int(p.width), int(p.height), 1}; return; }
        require(rect->left >= 0 && rect->top >= 0 && rect->left < rect->right && rect->top < rect->bottom &&
                unsigned(rect->right) <= p.width && unsigned(rect->bottom) <= p.height, "Copy rectangle");
        ends[0] = {rect->left, rect->top, 0};
        ends[1] = {rect->right, rect->bottom, 1};
    };
    VkImageBlit b{};
    b.srcSubresource = layer(source);
    b.dstSubresource = layer(dest);
    bounds(b.srcOffsets, from, src);
    bounds(b.dstOffsets, to, dst);
    const auto srcWidth = b.srcOffsets[1].x - b.srcOffsets[0].x;
    const auto srcHeight = b.srcOffsets[1].y - b.srcOffsets[0].y;
    bool same = source.texture->pixel.format == dest.texture->pixel.format &&
        b.dstOffsets[1].x - b.dstOffsets[0].x == srcWidth &&
        b.dstOffsets[1].y - b.dstOffsets[0].y == srcHeight;
    require(!source.texture->pixel.depth() && !dest.texture->pixel.depth(), "Depth copy unsupported");
    if (!same) require(!source.texture->pixel.blocked && !dest.texture->pixel.blocked, "Compressed blit");
    upload(*source.texture);
    upload(*dest.texture);
    barrier(source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    barrier(dest, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    auto a = source.texture->resident->image;
    auto z = dest.texture->resident->image;
    if (same) {
        VkImageCopy copy{b.srcSubresource, b.srcOffsets[0], b.dstSubresource, b.dstOffsets[0],
                         {unsigned(srcWidth), unsigned(srcHeight), 1}};
        vkCmdCopyImage(cmd, a, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, z,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    } else {
        vkCmdBlitImage(cmd, a, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, z,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    }
    to.written = true;
}

Texture &Campaign::Impl::fallback(Dimension kind)
{
    auto &dummy = nullImages.at(static_cast<unsigned>(kind));
    if (!dummy) {
        dummy = std::make_unique<Texture>(D3DFMT_A8R8G8B8, kind, 1, 1, 1, 1, 0, D3DPOOL_MANAGED);
        for (auto &p : dummy->planes) {
            p.bytes = {0, 0, 0, 255};
            dummy->markDirty(p);
        }
    }
    return *dummy;
}

} // namespace dao::gfx::game
