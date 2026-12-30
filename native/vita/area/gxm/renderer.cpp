#include "assets.h"
#ifdef DAO_GXM_STABLE_DEPTH
#include "depth_order.h"
#endif
#include "programs.h"
#include "surfaces.h"

#include <algorithm>
#include <cstring>

namespace dao::vita::gxm {
namespace {
// The same native-pixel quad coordinates clear the world viewport and
// composite the lower resolution texture before the HUD is drawn.
constexpr unsigned uiVertices = (maxRects + 1) * 4;
constexpr unsigned quadBytes = maxRects * 6 * sizeof(std::uint16_t);
constexpr unsigned contactOffset = quadBytes + 4 * (sizeof(TexturedVertex) + sizeof(std::uint32_t));
static_assert(contactOffset % 16 == 0 && maxContactVertices < indexLimit);
constexpr std::uint16_t halfOne = 0x3c00;

void rectangle(Flat *out, const Rect &r, float z)
{
    const float x = r.x, y = r.y, right = x + r.w, bottom = y + r.h;
    out[0] = {x, y, z, r.rgba};
    out[1] = {right, y, z, r.rgba};
    out[2] = {x, bottom, z, r.rgba};
    out[3] = {right, bottom, z, r.rgba};
}

void drawIndices(SceGxmContext *ctx, const std::uint8_t *indices, unsigned count, bool wide, gfx::Timing &timing)
{
    while (count) {
        const auto n = std::min<unsigned>(count, maxIndexBatch);
        check(sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES,
              wide ? SCE_GXM_INDEX_FORMAT_U32 : SCE_GXM_INDEX_FORMAT_U16, indices, n), "GXM draw");
        indices += n * (wide ? 4 : 2);
        count -= n;
        ++timing.draws;
        timing.triangles += n / 3;
    }
}

void flatState(SceGxmContext *ctx, bool clear)
{
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, clear ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
}

class RendererImpl final : public Renderer {
public:
    RendererImpl(unsigned w, unsigned h);
    ~RendererImpl() override;
    void upload(const Upload &) override;
    void resize(unsigned w, unsigned h) override;
    gfx::Usage usage() const override;
    RendererMetadata metadata() const override;
    unsigned contactsDrawn() const override { return contactCount; }
    texture_cache::Stats textureStats() const override
    {
        return assets ? assets->textureStats() : texture_cache::Stats{};
    }
    void trackPresentation(bool enabled) override { session.track(enabled); }
    bool pollPresentation(Presentation &p) override { return session.poll(p); }
    gfx::Timing render(const Frame &, gfx::Image *) override;

private:
    void initQuads();
    void prepare(const Frame &);
    void flat(bool clear, unsigned rects, gfx::Timing &);
    void composite(gfx::Timing &);
    void shadows(gfx::Timing &);
    void world(gfx::Timing &);
    void finish();
    void wait(std::uint64_t &micros);
    void endFrame();

    const std::uint64_t created = now();
    Session session;
    Context context;
    Programs programs;
    Target screen;
    std::unique_ptr<Target> reduced;
    std::unique_ptr<Assets> assets;
    std::vector<Draw> draws;
    Block quads, ui[2];
    unsigned contactCount = 0;
    gfx::Matrix contactProjection{};
    const TexturedVertex *blit = nullptr;
    const std::uint32_t *blitColors = nullptr;
    FrameSlots<displayBuffers> slots;
    std::uint64_t serial = 0;
    struct Fence {
        SceGxmNotification done{};
        bool pending = false;
    } fences[2];
    bool inScene = false;
    double pipelineMs = 0;
};

RendererImpl::RendererImpl(unsigned w, unsigned h)
{
    context.init();
    programs.init();
    screen.init(width, height, true);
    initQuads();
    auto *region = sceGxmGetNotificationRegion();
    if (region) {
        for (unsigned i = 0; i < 2; ++i) {
            fences[i].done.address = region + i;
            fences[i].done.value = region[i];
        }
    }
    resize(w, h);
    pipelineMs = (now() - created) / 1000.;
}

RendererImpl::~RendererImpl()
{
    finish();
    session.drain();
}

void RendererImpl::initQuads()
{
    quads.allocate("DAO quads", contactOffset + sizeof(contactIndices));
    auto *dst = quads.data<std::uint16_t>();
    for (unsigned i = 0; i < maxRects; ++i) {
        for (unsigned index : {0, 1, 2, 2, 1, 3}) *dst++ = static_cast<std::uint16_t>(4 * i + index);
    }
    TexturedVertex rectangle[4]{};
    rectangle[1].x = rectangle[3].x = width;
    rectangle[2].y = rectangle[3].y = height;
    rectangle[1].u = rectangle[3].u = halfOne;
    rectangle[2].v = rectangle[3].v = halfOne;
    blit = reinterpret_cast<const TexturedVertex *>(quads.data() + quadBytes);
    std::memcpy(quads.data() + quadBytes, rectangle, sizeof(rectangle));
    auto *white = reinterpret_cast<std::uint32_t *>(quads.data() + quadBytes + sizeof(rectangle));
    std::fill_n(white, 4, 0xffffffffu);
    blitColors = white;
    std::memcpy(quads.data() + contactOffset, contactIndices.data(), sizeof(contactIndices));
    for (auto &stream : ui)
        stream.allocate("DAO colors", (uiVertices + maxContactVertices) * sizeof(Flat));
}

void RendererImpl::finish()
{
    if (inScene) {
        sceGxmEndScene(context.get(), nullptr, nullptr);
        inScene = false;
    }
    sceGxmFinish(context.get());
    for (auto &fence : fences) fence.pending = false;
}

void RendererImpl::wait(std::uint64_t &micros)
{
    auto &fence = fences[slots.staging()];
    if (!fence.pending) return;
    const auto start = now();
    if (fence.done.address) check(sceGxmNotificationWait(&fence.done), "GXM frame fence");
    else sceGxmFinish(context.get());
    fence.pending = false;
    micros += now() - start;
}

void RendererImpl::endFrame()
{
    auto &fence = fences[slots.staging()];
    ++fence.done.value;
    check(sceGxmEndScene(context.get(), nullptr, fence.done.address ? &fence.done : nullptr), "GXM end");
    inScene = false;
    fence.pending = true;
}

void RendererImpl::resize(unsigned w, unsigned h)
{
    if (w == width && h == height) {
        if (reduced) {
            finish();
            reduced.reset();
        }
        return;
    }
    if (!((w == 720 && h == 408) || (w == 480 && h == 272)))
        throw std::runtime_error("Unsupported Vita world resolution");
    if (reduced && reduced->w == w && reduced->h == h) return;
    finish();
    auto target = std::make_unique<Target>();
    target->init(w, h, false);
    reduced = std::move(target);
}

void RendererImpl::upload(const Upload &data)
{
    finish();
    // Reclaim the previous level first. Large packs need the same CDRAM,
    // and a failed upload must leave the independent HUD usable.
    draws.clear();
    assets.reset();
    assets = std::make_unique<Assets>(data);
}

gfx::Usage RendererImpl::usage() const
{
    gfx::Usage result;
    result.pipelineMs = pipelineMs;
    result.targetBytes = screen.memory() + (reduced ? reduced->memory() : 0);
    result.stagingBytes = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE + context.memory() + programs.memory() +
                          quads.size() + ui[0].size() + ui[1].size();
    if (assets) assets->measure(result);
    return result;
}

RendererMetadata RendererImpl::metadata() const
{
    auto result = assets ? assets->metadata() : RendererMetadata{};
    result.draws = draws.capacity()*sizeof(Draw);
    return result;
}

void RendererImpl::prepare(const Frame &frame)
{
    const auto slot = slots.staging();
    if (frame.ui.size() > maxRects) throw std::runtime_error("Too many HUD rectangles");
    draws.clear();
    if (assets) assets->prepare(frame, slot, draws);
    else if (!frame.batches.empty()) throw std::runtime_error("No area uploaded");
    auto *dst = ui[slot].data<Flat>();
    rectangle(dst, {0, 0, width, height, frame.clear | 0xff000000u}, 1.f);
    for (const Rect &r : frame.ui) {
        dst += 4;
        rectangle(dst, r, 0.f);
    }
    // This slot has retired. The tail of its stream is independent of the
    // clear and HUD ranges, including a frame with all 4096 rectangles.
    contactCount = 0;
    if (frame.contacts.count && !draws.empty() && !draws.front().blend) {
        contactCount = buildContacts(frame.contacts, ui[slot].data<Flat>() + uiVertices);
        if (contactCount) contactProjection = projection(frame.contacts.clip);
    }
}

void RendererImpl::flat(bool clear, unsigned rects, gfx::Timing &timing)
{
    if (!rects) return;
    auto *ctx = context.get();
    flatState(ctx, clear);
    programs.flat(ctx, pixels(), !clear);
    const auto *start = ui[slots.staging()].data<Flat>() + (clear ? 0 : 4);
    check(sceGxmSetVertexStream(ctx, 0, start), "GXM HUD");
    drawIndices(ctx, quads.data(), rects * 6, false, timing);
}

void RendererImpl::composite(gfx::Timing &timing)
{
    auto *ctx = context.get();
    flatState(ctx, false);
    programs.texture(ctx, false, false, false);
    programs.transform(ctx, pixels());
    check(sceGxmSetVertexStream(ctx, 0, blit), "GXM screen quad");
    check(sceGxmSetVertexStream(ctx, 1, blitColors), "GXM screen colors");
    check(sceGxmSetFragmentTexture(ctx, 0, &reduced->buffers[slots.staging()].sample), "GXM screen image");
    ++timing.bindings;
    drawIndices(ctx, quads.data(), 6, false, timing);
}

void RendererImpl::shadows(gfx::Timing &timing)
{
    auto *ctx = context.get();
    // Retain the world's LESS_EQUAL test against the floor and actors.
    // Later translucent surfaces can cover the shadows without occlusion.
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    programs.flat(ctx, contactProjection, true);
    check(sceGxmSetVertexStream(ctx, 0, ui[slots.staging()].data<Flat>() + uiVertices), "GXM contacts");
    drawIndices(ctx, quads.data() + contactOffset, contactCount * indicesPerContact, false, timing);
}

void RendererImpl::world(gfx::Timing &timing)
{
    auto *ctx = context.get();
    const SceGxmTexture *bound = nullptr;
    const Draw *previous = nullptr;
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    bool pending = contactCount != 0;
#ifdef DAO_GXM_CULL_STATIC
    auto winding = gfx::Cull::none;
#endif
#ifdef DAO_GXM_STABLE_DEPTH
    auto mode = DepthPass::forward;
#endif
    auto submit = [&](const Draw &d) {
        if (!d.count) return;
#ifdef DAO_GXM_CULL_STATIC
        if (winding != d.front) {
            // Projection and viewport each invert Y, preserving the
            // desktop screen winding. GXM takes the winding to reject.
            winding = d.front;
            sceGxmSetCullMode(ctx, winding == gfx::Cull::frontCCW ? SCE_GXM_CULL_CW :
                                   winding == gfx::Cull::frontCW ? SCE_GXM_CULL_CCW :
                                                                  SCE_GXM_CULL_NONE);
        }
#endif
        if (pending && d.blend) {
            shadows(timing);
            pending = false;
            previous = nullptr; // flat shader and contact stream are current
            bound = nullptr;
        }
        if (!previous || previous->blend != d.blend)
            sceGxmSetFrontDepthWriteEnable(ctx, d.blend ? SCE_GXM_DEPTH_WRITE_DISABLED : SCE_GXM_DEPTH_WRITE_ENABLED);
        const bool change = !previous || previous->wide != d.wide || previous->cut != d.cut ||
                            previous->blend != d.blend;
        if (change) programs.texture(ctx, d.cut, d.blend, d.wide);
        programs.transform(ctx, d.clip);
        if (change || previous->vertices != d.vertices)
            check(sceGxmSetVertexStream(ctx, 0, d.vertices), "GXM geometry");
        if (change || previous->colors != d.colors)
            check(sceGxmSetVertexStream(ctx, 1, d.colors), "GXM lighting");
        if (bound != d.texture) {
            check(sceGxmSetFragmentTexture(ctx, 0, d.texture), "GXM material");
            bound = d.texture;
            ++timing.bindings;
        }
#ifdef DAO_GXM_STABLE_DEPTH
        if (mode == DepthPass::reverse) drawIndices(ctx, d.reverse, d.reverseCount, false, timing);
        else
#endif
            drawIndices(ctx, d.indices, d.count, d.wide, timing);
        previous = &d;
        ++timing.instances;
    };
#ifdef DAO_GXM_STABLE_DEPTH
    stableDepth(draws, [&](const Draw &d, DepthPass pass) {
        if (mode != pass) {
            mode = pass;
            sceGxmSetFrontDepthFunc(ctx, pass == DepthPass::reverse ? SCE_GXM_DEPTH_FUNC_LESS :
                                         pass == DepthPass::clear ? SCE_GXM_DEPTH_FUNC_EQUAL :
                                                                    SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        }
        submit(d);
    });
    if (mode != DepthPass::forward) sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
#elif defined(DAO_GXM_OPAQUE_FIRST)
    opaqueFirst(draws, submit);
#else
    for (const auto &d : draws) submit(d);
#endif
#ifdef DAO_GXM_CULL_STATIC
    if (winding != gfx::Cull::none) sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
#endif
    if (pending) shadows(timing);
}

gfx::Timing RendererImpl::render(const Frame &frame, gfx::Image *readback)
{
    const auto start = now();
    std::uint64_t waited = 0;
    gfx::Timing timing;
    // A GXM notification stores a value chosen at submission. It has no
    // timestamp. CPU waits and queue delays cannot measure GPU execution.
    timing.gpuMs = -1;
    wait(waited); // the previous use of this slot's CPU-written streams
    prepare(frame);
    const bool upscale = reduced && !draws.empty();
    auto begin = [&](Target &target, unsigned slot) {
        waited += target.begin(context.get(), slot);
        inScene = true;
    };
    try {
        if (upscale) begin(*reduced, slots.staging());
        else begin(screen, slots.next());
        flat(true, 1, timing);
        world(timing);
        if (upscale) {
            // The offscreen write and subsequent texture read are both
            // fragment work in this immediate context. Only the display
            // scene needs a notification for the CPU to reuse this slot.
            check(sceGxmEndScene(context.get(), nullptr, nullptr), "GXM offscreen end");
            inScene = false;
            begin(screen, slots.next());
            composite(timing);
        }
        flat(false, frame.ui.size(), timing);
        const auto submission = session.stamp(serial + 1,frame.paced);
        endFrame();

        auto &buffer = screen.buffers[slots.next()];
        check(sceGxmPadHeartbeat(&buffer.surface, buffer.sync), "GXM heartbeat");
        if (readback) {
            wait(waited);
            readback->width = width;
            readback->height = height;
            readback->format = gfx::Format::rgba8;
            readback->levels = 1;
            readback->opaque = true;
            const auto *first = buffer.memory.data();
            readback->rgba.assign(first, first + width * height * 4);
            // The LCD ignores framebuffer alpha, including texture masks.
            for (std::size_t i = 3; i < readback->rgba.size(); i += 4) readback->rgba[i] = 255;
        }
        const auto before = now();
        session.enqueue(screen.buffers[slots.previous()].sync, buffer.sync, buffer.memory.data(), submission);
        waited += now() - before;
        slots.advance();
    } catch (...) {
        finish();
        throw;
    }
    timing.serial = ++serial;
    timing.waitMs = waited / 1000.;
    timing.cpuMs = (now() - start - waited) / 1000.;
    return timing;
}
} // namespace
} // namespace dao::vita::gxm

namespace dao::vita {
std::unique_ptr<Renderer> makeGxmRenderer(unsigned width, unsigned height)
{
    return std::make_unique<gxm::RendererImpl>(width, height);
}
} // namespace dao::vita
