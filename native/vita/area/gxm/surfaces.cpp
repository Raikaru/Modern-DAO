#include "surfaces.h"

#include <cstring>

namespace dao::vita::gxm {
Session::Session()
{
    SceGxmInitializeParams params{};
#ifdef DAO_GXM_TWO_PENDING
    // A front buffer and two queued swaps need three distinct surfaces.
    // The two independently fenced CPU staging slots never change here.
    static_assert(displayBuffers == 3);
    params.displayQueueMaxPendingCount = 2;
#else
    params.displayQueueMaxPendingCount = 1;
#endif
    params.displayQueueCallback = display;
    params.displayQueueCallbackDataSize = sizeof(Flip);
    params.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    check(sceGxmInitialize(&params), "GXM initialize");
}

void Session::display(const void *data)
{
    // The display queue copies these bytes. Do not assume its callback
    // storage has the alignment required by our 64-bit timestamps.
    Flip flip;
    std::memcpy(&flip, data, sizeof(flip));
    const auto ready = flip.ticket.series ? now() : 0;
    SceDisplayFrameBuf frame{};
    frame.size = sizeof(frame);
    frame.base = flip.address;
    frame.pitch = width;
    frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame.width = width;
    frame.height = height;
    auto &cadence = flip.session->cadence;
    const bool paced = flip.ticket.paced;
    int result = 0;
    if (paced && cadence.hold(true, static_cast<std::uint32_t>(sceDisplayGetVcount())))
        result = sceDisplayWaitVblankStart();
    if (result >= 0) result = sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    // Wait on this buffer's flip in either mode. A generic vblank wait can
    // miss an edge if the callback was preempted just after SetFrameBuf.
    if (result >= 0) result = sceDisplayWaitSetFrameBuf();
    if (result < 0) {
        flip.session->status.store(result, std::memory_order_release);
    } else {
        const auto presented = flip.ticket.series ? now() : 0;
        const auto count = (paced || flip.ticket.series) ? static_cast<std::uint32_t>(sceDisplayGetVcount()) : 0;
        cadence.record(paced,count);
        if (flip.ticket.series) flip.session->history.complete(flip.ticket, ready, presented, count);
    }
}

void Session::enqueue(SceGxmSyncObject *oldBuffer, SceGxmSyncObject *nextBuffer, void *framebuffer,
                      PresentationQueue::Ticket ticket)
{
    check(status.load(std::memory_order_acquire), "Display swap");
    const Flip flip{this, framebuffer, ticket};
    check(sceGxmDisplayQueueAddEntry(oldBuffer, nextBuffer, &flip), "GXM display queue");
    queued = true;
}

void Session::drain()
{
    if (queued) {
        sceGxmDisplayQueueFinish();
        // Stop scan-out before freeing either display allocation.
        sceDisplaySetFrameBuf(nullptr, SCE_DISPLAY_SETBUF_NEXTFRAME);
        sceDisplayWaitVblankStart();
        queued = false;
    }
}

Session::~Session()
{
    drain();
    sceGxmTerminate();
}

void Context::init()
{
    commands.allocate("DAO commands", SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE);
    vertex.allocate("DAO vertex ring", SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE);
    fragment.allocate("DAO fragment ring", SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE);
    usse.allocate("DAO USSE ring", SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE, Block::Kind::fragmentUsse);
    SceGxmContextParams params{};
    params.hostMem = host.data();
    params.hostMemSize = host.size();
    params.vdmRingBufferMem = commands.data();
    params.vdmRingBufferMemSize = commands.size();
    params.vertexRingBufferMem = vertex.data();
    params.vertexRingBufferMemSize = vertex.size();
    params.fragmentRingBufferMem = fragment.data();
    params.fragmentRingBufferMemSize = fragment.size();
    params.fragmentUsseRingBufferMem = usse.data();
    params.fragmentUsseRingBufferMemSize = usse.size();
    params.fragmentUsseRingBufferOffset = usse.usse();
    check(sceGxmCreateContext(&params, &context), "GXM context");
}

Context::~Context()
{
    if (context) sceGxmDestroyContext(context);
}

unsigned Context::memory() const
{
    return commands.size() + vertex.size() + fragment.size() + usse.size() + host.size();
}

Buffer::~Buffer()
{
    if (sync) sceGxmSyncObjectDestroy(sync);
}

void Target::init(unsigned x, unsigned y, bool screen)
{
    w = x;
    h = y;
    SceGxmRenderTargetParams params{};
    params.width = w;
    params.height = h;
    params.scenesPerFrame = 1;
    params.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    params.driverMemBlock = -1;
    check(sceGxmCreateRenderTarget(&params, &target), "GXM render target");

    // All supported widths are multiples of eight. A linear texture can
    // therefore sample a reduced target with the same pitch without a copy.
    // Reduced targets are only ever referenced by the two fenced slots.
    for (unsigned i = 0; i < (screen ? displayBuffers : 2); ++i) {
        auto &buffer = buffers[i];
        buffer.memory.allocate("DAO color", w * h * 4,
                               screen ? Block::Kind::display : Block::Kind::surface);
        auto *base = buffer.memory.data();
        std::memset(base, 0, w * h * 4);
        check(sceGxmColorSurfaceInit(&buffer.surface, SCE_GXM_COLOR_FORMAT_A8B8G8R8,
              SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
              SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, w, h, w, base), "GXM color surface");
        if (screen) {
            check(sceGxmSyncObjectCreate(&buffer.sync), "GXM buffer sync");
        } else {
            auto *tex = &buffer.sample;
            check(sceGxmTextureInitLinear(tex, base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, 1),
                  "GXM screen texture");
            check(sceGxmTextureSetMinFilter(tex, SCE_GXM_TEXTURE_FILTER_LINEAR), "GXM screen min");
            check(sceGxmTextureSetMagFilter(tex, SCE_GXM_TEXTURE_FILTER_LINEAR), "GXM screen mag");
            check(sceGxmTextureSetUAddrMode(tex, SCE_GXM_TEXTURE_ADDR_CLAMP), "GXM screen U");
            check(sceGxmTextureSetVAddrMode(tex, SCE_GXM_TEXTURE_ADDR_CLAMP), "GXM screen V");
        }
    }

    const unsigned stride = rounded(w, SCE_GXM_TILE_SIZEX);
    z.allocate("DAO depth", stride * rounded(h, SCE_GXM_TILE_SIZEY) * 4, Block::Kind::surface);
    check(sceGxmDepthStencilSurfaceInit(&depth, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
          SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, stride, z.data(), nullptr), "GXM depth surface");
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&depth, 1.f);
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&depth, 0);
}

Target::~Target()
{
    if (target) sceGxmDestroyRenderTarget(target);
}

std::uint64_t Target::begin(SceGxmContext *ctx, unsigned slot) const
{
    const auto &buffer = buffers[slot];
    const auto started = now();
    check(sceGxmBeginScene(ctx, 0, target, nullptr, nullptr, buffer.sync, &buffer.surface, &depth), "GXM begin");
    const auto elapsed = now() - started;
    sceGxmSetViewport(ctx, .5f * w, .5f * w, .5f * h, -.5f * h, .5f, .5f);
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetTwoSidedEnable(ctx, SCE_GXM_TWO_SIDED_DISABLED);
    return elapsed;
}

unsigned Target::memory() const
{
    auto bytes = z.size();
    for (const auto &buffer : buffers) bytes += buffer.memory.size();
    return bytes;
}
} // namespace dao::vita::gxm
