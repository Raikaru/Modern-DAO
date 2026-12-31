#include "objects.h"

namespace dao::gfx::game {
namespace {

template<class T>
HRESULT get(T *out, const T &value)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out = value;
    return D3D_OK;
}

unsigned samplerSlot(DWORD stage)
{
    if (stage < pixelSlots) return stage;
    if (stage >= D3DVERTEXTEXTURESAMPLER0 && stage <= D3DVERTEXTEXTURESAMPLER3)
        return pixelSlots + (stage - D3DVERTEXTEXTURESAMPLER0);
    return textureSlots;
}

// Boolean registers are individually addressed. The shader compiler's
// constant buffer layout uses a whole 16-byte slot even for one scalar.
template<unsigned bank, class T>
HRESULT constants(Constants &registers, UINT first, T *values, UINT count)
{
    auto &data = [&]() -> auto & {
        if constexpr (bank == 0) return registers.floats;
        else if constexpr (bank == 1) return registers.integers;
        else return registers.booleans;
    }();
    if (!values || first > data.size() || count > data.size() - first) return D3DERR_INVALIDCALL;
    if (!count) return D3D_OK;
    if constexpr (std::is_const_v<T>) {
        if constexpr (bank == 2) {
            for (unsigned i = 0; i < count; ++i) data[first + i][0] = values[i] != 0;
        } else {
            if (!std::memcmp(data.data() + first, values, sizeof(data[0]) * count)) return D3D_OK;
            std::memcpy(data.data() + first, values, sizeof(data[0]) * count);
        }
        ++registers.revisions[bank];
    } else {
        if constexpr (bank == 2) {
            for (unsigned i = 0; i < count; ++i) values[i] = data[first + i][0];
        } else std::memcpy(values, data.data() + first, sizeof(data[0]) * count);
    }
    return D3D_OK;
}

class Swap final : public Child<IDirect3DSwapChain9, IID_IDirect3DSwapChain9> {
    D3DPRESENT_PARAMETERS parameters;
public:
    Swap(Shared c, D3DPRESENT_PARAMETERS p) : Child(c), parameters(p) {}
    HRESULT Present(const RECT *src, const RECT *dst, HWND window, const RGNDATA *dirty, DWORD) override {
        return context->device->Present(src, dst, window, dirty);
    }
    HRESULT GetFrontBufferData(IDirect3DSurface9 *dest) override { return context->device->GetFrontBufferData(0, dest); }
    HRESULT GetBackBuffer(UINT i, D3DBACKBUFFER_TYPE type, IDirect3DSurface9 **out) override {
        return context->device->GetBackBuffer(0, i, type, out);
    }
    HRESULT GetRasterStatus(D3DRASTER_STATUS *) override { return D3DERR_INVALIDCALL; }
    HRESULT GetDisplayMode(D3DDISPLAYMODE *out) override { return context->device->GetDisplayMode(0, out); }
    HRESULT GetPresentParameters(D3DPRESENT_PARAMETERS *out) override { return get(out, parameters); }
};

class Device final : public Object<IDirect3DDevice9, IID_IDirect3DDevice9> {
    Shared context;
    Ref<IDirect3D9> api;
    D3DDEVICE_CREATION_PARAMETERS creation;
    D3DPRESENT_PARAMETERS params;
    Ref<IDirect3DSurface9> back, depth;
    std::array<Ref<IDirect3DSurface9>, 4> targets;
    std::array<Ref<IDirect3DBaseTexture9>, textureSlots> textures;
    std::array<Ref<IDirect3DVertexBuffer9>, 16> streams;
    Ref<IDirect3DIndexBuffer9> indices;
    Ref<IDirect3DVertexDeclaration9> layout;
    BoundProgram<IDirect3DVertexShader9, Vertex> vertex;
    BoundProgram<IDirect3DPixelShader9, Fragment> fragment;
    State state;
    DWORD fvf = 0;
    BOOL cursor = FALSE;
    D3DGAMMARAMP gamma{};
    std::array<std::array<DWORD, D3DTSS_CONSTANT + 1>, 8> stageStates{};

    void setup() {
        const auto w = params.BackBufferWidth, h = params.BackBufferHeight;
        auto image = std::make_shared<Texture>(params.BackBufferFormat, Dimension::image, w, h, 1, 1,
                                               D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT);
        back.attach(new Surface(context, std::move(image)));
        SetRenderTarget(0, back.get());
        if (params.EnableAutoDepthStencil) {
            auto z = std::make_shared<Texture>(params.AutoDepthStencilFormat, Dimension::image, w, h, 1, 1,
                                               D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT);
            depth.attach(new Surface(context, std::move(z)));
            state.depth = surface(depth.get());
        }
    }
    template<class ImageType, class I>
    HRESULT makeImage(I **out, Dimension kind, UINT w, UINT h, UINT d, UINT levels, DWORD usage, D3DFORMAT f, D3DPOOL pool) {
        if (!out) return D3DERR_INVALIDCALL;
        *out = nullptr;
        if (!context->gpu.supports(f, usage)) return D3DERR_NOTAVAILABLE;
        return attempt("image", [&] {
            *out = new ImageType(context, std::make_shared<Texture>(f, kind, w, h, d, levels, usage, pool));
        });
    }
    HRESULT draw(const Batch &batch) {
        std::lock_guard guard(context->lock);
        return attempt("draw", [&] { context->gpu.draw(state, batch); });
    }
public:
    Device(IDirect3D9 *parent, D3DDEVICE_CREATION_PARAMETERS info, const D3DPRESENT_PARAMETERS &p)
        : context(std::make_shared<Context>(this, p.BackBufferWidth, p.BackBufferHeight,
                  reinterpret_cast<SDL_Window *>(p.hDeviceWindow ? p.hDeviceWindow : info.hFocusWindow),
                  p.PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE)),
          creation(info), params(p) {
        api.bind(parent);
        setup();
    }
    ~Device() override { context->device = nullptr; }

    HRESULT TestCooperativeLevel() override { return D3D_OK; }
    UINT GetAvailableTextureMem() override { return 1024u * 1024 * 1024; }
    HRESULT EvictManagedResources() override { return D3D_OK; }
    HRESULT GetDirect3D(IDirect3D9 **out) override { return api.copy(out); }
    HRESULT GetDeviceCaps(D3DCAPS9 *out) override { return api.get()->GetDeviceCaps(0, creation.DeviceType, out); }
    HRESULT GetDisplayMode(UINT i, D3DDISPLAYMODE *out) override {
        if (i) return D3DERR_INVALIDCALL;
        return get(out, {params.BackBufferWidth, params.BackBufferHeight, 60, params.BackBufferFormat});
    }
    HRESULT GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS *out) override { return get(out, creation); }
    HRESULT SetCursorProperties(UINT, UINT, IDirect3DSurface9 *) override { return D3DERR_NOTAVAILABLE; }
    void SetCursorPosition(int, int, DWORD) override {}
    BOOL ShowCursor(BOOL value) override { return std::exchange(cursor, value); }
    HRESULT CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS *, IDirect3DSwapChain9 **) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetSwapChain(UINT i, IDirect3DSwapChain9 **out) override {
        if (i) return D3DERR_INVALIDCALL;
        return create<IDirect3DSwapChain9, Swap>(out, context, params);
    }
    UINT GetNumberOfSwapChains() override { return 1; }
    HRESULT Reset(D3DPRESENT_PARAMETERS *p) override {
        if (!p || p->MultiSampleType != D3DMULTISAMPLE_NONE) return D3DERR_INVALIDCALL;
        std::lock_guard guard(context->lock);
        return attempt("reset", [&] {
            if (!p->BackBufferWidth) p->BackBufferWidth = params.BackBufferWidth;
            if (!p->BackBufferHeight) p->BackBufferHeight = params.BackBufferHeight;
            if (p->BackBufferFormat == D3DFMT_UNKNOWN) p->BackBufferFormat = params.BackBufferFormat;
            context->gpu.resize(p->BackBufferWidth, p->BackBufferHeight,
                                p->PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE);
            for (auto &item : targets) item.bind(nullptr);
            for (auto &item : textures) item.bind(nullptr);
            for (auto &item : streams) item.bind(nullptr);
            indices.bind(nullptr);
            layout.bind(nullptr);
            vertex.bind(nullptr);
            fragment.bind(nullptr);
            depth.bind(nullptr);
            state = {};
            params = *p;
            setup();
        });
    }
    HRESULT Present(const RECT *, const RECT *, HWND, const RGNDATA *) override {
        std::lock_guard guard(context->lock);
        return attempt("present", [&] { context->gpu.present(surface(back.get())); });
    }
    HRESULT GetBackBuffer(UINT i, UINT index, D3DBACKBUFFER_TYPE, IDirect3DSurface9 **out) override {
        return i || index ? D3DERR_INVALIDCALL : back.copy(out);
    }
    HRESULT GetRasterStatus(UINT, D3DRASTER_STATUS *) override { return D3DERR_INVALIDCALL; }
    HRESULT SetDialogBoxMode(BOOL) override { return D3DERR_NOTAVAILABLE; }
    void SetGammaRamp(UINT, DWORD, const D3DGAMMARAMP *value) override { if (value) gamma = *value; }
    void GetGammaRamp(UINT, D3DGAMMARAMP *out) override { if (out) *out = gamma; }

    HRESULT CreateTexture(UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT f,
                          D3DPOOL pool, IDirect3DTexture9 **out, HANDLE *) override {
        return makeImage<Image>(out, Dimension::image, w, h, 1, levels, usage, f, pool);
    }
    HRESULT CreateVolumeTexture(UINT w, UINT h, UINT d, UINT levels, DWORD usage, D3DFORMAT f,
                                D3DPOOL pool, IDirect3DVolumeTexture9 **out, HANDLE *) override {
        return makeImage<Image3D>(out, Dimension::volume, w, h, d, levels, usage, f, pool);
    }
    HRESULT CreateCubeTexture(UINT w, UINT levels, DWORD usage, D3DFORMAT f,
                              D3DPOOL pool, IDirect3DCubeTexture9 **out, HANDLE *) override {
        return makeImage<Cube>(out, Dimension::cube, w, w, 1, levels, usage, f, pool);
    }
    HRESULT CreateVertexBuffer(UINT n, DWORD usage, DWORD f, D3DPOOL pool, IDirect3DVertexBuffer9 **out, HANDLE *) override {
        if (!n) return D3DERR_INVALIDCALL;
        D3DVERTEXBUFFER_DESC d{D3DFMT_VERTEXDATA, D3DRTYPE_VERTEXBUFFER, usage, pool, n, f};
        return create<IDirect3DVertexBuffer9, Vertices>(out, context, d);
    }
    HRESULT CreateIndexBuffer(UINT n, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DIndexBuffer9 **out, HANDLE *) override {
        if (!n || (f != D3DFMT_INDEX16 && f != D3DFMT_INDEX32)) return D3DERR_INVALIDCALL;
        D3DINDEXBUFFER_DESC d{f, D3DRTYPE_INDEXBUFFER, usage, pool, n};
        return create<IDirect3DIndexBuffer9, Indices>(out, context, d);
    }
    HRESULT CreateRenderTarget(UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms, DWORD, BOOL,
                               IDirect3DSurface9 **out, HANDLE *) override {
        if (ms) return D3DERR_NOTAVAILABLE;
        return makeImage<Surface>(out, Dimension::image, w, h, 1, 1, D3DUSAGE_RENDERTARGET, f, D3DPOOL_DEFAULT);
    }
    HRESULT CreateDepthStencilSurface(UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms, DWORD, BOOL,
                                      IDirect3DSurface9 **out, HANDLE *) override {
        if (ms) return D3DERR_NOTAVAILABLE;
        return makeImage<Surface>(out, Dimension::image, w, h, 1, 1, D3DUSAGE_DEPTHSTENCIL, f, D3DPOOL_DEFAULT);
    }
    HRESULT CreateOffscreenPlainSurface(UINT w, UINT h, D3DFORMAT f, D3DPOOL pool,
                                        IDirect3DSurface9 **out, HANDLE *) override {
        return makeImage<Surface>(out, Dimension::image, w, h, 1, 1, 0, f, pool);
    }

    HRESULT UpdateSurface(IDirect3DSurface9 *src, const RECT *r, IDirect3DSurface9 *dst, const POINT *origin) override {
        if (!src || !dst) return D3DERR_INVALIDCALL;
        auto &p = surface(src).pixels();
        RECT from = r ? *r : RECT{0, 0, LONG(p.width), LONG(p.height)};
        POINT pt = origin ? *origin : POINT{};
        RECT to{pt.x, pt.y, pt.x + from.right - from.left, pt.y + from.bottom - from.top};
        return StretchRect(src, &from, dst, &to, D3DTEXF_NONE);
    }
    HRESULT UpdateTexture(IDirect3DBaseTexture9 *src, IDirect3DBaseTexture9 *dst) override {
        auto *a = texture(src), *b = texture(dst);
        if (!a || !b || a == b || a->type != b->type || a->format != b->format) return D3DERR_INVALIDCALL;
        std::lock_guard guard(context->lock);
        return attempt("texture update", [&] {
            unsigned first = 0;
            while (first < a->levels && (a->plane(first).width != b->plane(0).width ||
                                          a->plane(first).height != b->plane(0).height ||
                                          a->plane(first).depth != b->plane(0).depth)) ++first;
            if (first == a->levels) throw std::runtime_error("Unmatched mip size");
            for (unsigned face = 0; face < a->layers; ++face) {
                for (unsigned i = 0; i < b->levels && i + first < a->levels; ++i) {
                    auto &from = a->plane(first + i, face);
                    auto &to = b->plane(i, face);
                    if (from.written) context->gpu.read({a, first + i, face});
                    if (from.bytes.empty()) continue;
                    to.bytes = from.bytes;
                    b->markDirty(to);
                }
            }
        });
    }
    HRESULT GetRenderTargetData(IDirect3DSurface9 *src, IDirect3DSurface9 *dst) override {
        auto result = StretchRect(src, nullptr, dst, nullptr, D3DTEXF_NONE);
        if (FAILED(result)) return result;
        std::lock_guard guard(context->lock);
        return attempt("read pixels", [&] { context->gpu.read(surface(dst)); });
    }
    HRESULT GetFrontBufferData(UINT i, IDirect3DSurface9 *dst) override {
        return i ? D3DERR_INVALIDCALL : GetRenderTargetData(back.get(), dst);
    }
    HRESULT StretchRect(IDirect3DSurface9 *src, const RECT *from, IDirect3DSurface9 *dst,
                        const RECT *to, D3DTEXTUREFILTERTYPE filter) override {
        if (!src || !dst) return D3DERR_INVALIDCALL;
        std::lock_guard guard(context->lock);
        return attempt("blit", [&] { context->gpu.copy(surface(src), from, surface(dst), to, filter == D3DTEXF_LINEAR); });
    }
    HRESULT ColorFill(IDirect3DSurface9 *dest, const RECT *r, D3DCOLOR color) override {
        if (!dest) return D3DERR_INVALIDCALL;
        State fill;
        auto v = surface(dest);
        if (!v.texture->attachment()) return D3DERR_INVALIDCALL;
        fill.colors[0] = v;
        fill.viewport = {0, 0, v.pixels().width, v.pixels().height, 0, 1};
        D3DRECT rect{};
        if (r) rect = {r->left, r->top, r->right, r->bottom};
        std::lock_guard guard(context->lock);
        return attempt("color fill", [&] { context->gpu.clear(fill, D3DCLEAR_TARGET, color, 1, 0, r ? 1 : 0, &rect); });
    }
    HRESULT SetRenderTarget(DWORD i, IDirect3DSurface9 *value) override {
        if (i >= targets.size() || (!i && !value)) return D3DERR_INVALIDCALL;
        auto v = surface(value);
        if (v && !(v.texture->usage & D3DUSAGE_RENDERTARGET)) return D3DERR_INVALIDCALL;
        targets[i].bind(value);
        state.colors[i] = v;
        if (!i) {
            auto &p = v.pixels();
            state.viewport = {0, 0, p.width, p.height, 0, 1};
            state.scissor = {0, 0, LONG(p.width), LONG(p.height)};
        }
        return D3D_OK;
    }
    HRESULT GetRenderTarget(DWORD i, IDirect3DSurface9 **out) override {
        if (i >= targets.size() || !out) return D3DERR_INVALIDCALL;
        targets[i].copy(out);
        return *out ? D3D_OK : D3DERR_NOTFOUND;
    }
    HRESULT SetDepthStencilSurface(IDirect3DSurface9 *value) override {
        std::lock_guard guard(context->lock);
        auto v = surface(value);
        if (v && !(v.texture->usage & D3DUSAGE_DEPTHSTENCIL)) return D3DERR_INVALIDCALL;
        depth.bind(value);
        state.depth = v;
        return D3D_OK;
    }
    HRESULT GetDepthStencilSurface(IDirect3DSurface9 **out) override {
        if (!out) return D3DERR_INVALIDCALL;
        // A GUI preview can borrow the surface on the update thread. Keep
        // the binding alive until copy() has acquired its own reference.
        std::lock_guard guard(context->lock);
        depth.copy(out);
        return *out ? D3D_OK : D3DERR_NOTFOUND;
    }
    HRESULT BeginScene() override { return D3D_OK; }
    HRESULT EndScene() override { return D3D_OK; }
    HRESULT Clear(DWORD n, const D3DRECT *r, DWORD flags, D3DCOLOR color, float z, DWORD stencil) override {
        if (n && !r) return D3DERR_INVALIDCALL;
        std::lock_guard guard(context->lock);
        return attempt("clear", [&] { context->gpu.clear(state, flags, color, z, stencil, n, r); });
    }
    HRESULT SetViewport(const D3DVIEWPORT9 *v) override {
        if (!v || !v->Width || !v->Height) return D3DERR_INVALIDCALL;
        state.viewport = *v;
        return D3D_OK;
    }
    HRESULT GetViewport(D3DVIEWPORT9 *out) override { return get(out, state.viewport); }
    HRESULT SetScissorRect(const RECT *r) override {
        if (!r) return D3DERR_INVALIDCALL;
        state.scissor = *r;
        return D3D_OK;
    }
    HRESULT GetScissorRect(RECT *out) override { return get(out, state.scissor); }
    HRESULT SetRenderState(D3DRENDERSTATETYPE type, DWORD v) override {
        if (unsigned(type) >= state.rs.size()) return D3DERR_INVALIDCALL;
        state.rs[type] = v;
        return D3D_OK;
    }
    HRESULT GetRenderState(D3DRENDERSTATETYPE type, DWORD *out) override {
        return unsigned(type) < state.rs.size() ? get(out, state.rs[type]) : D3DERR_INVALIDCALL;
    }
    HRESULT GetTexture(DWORD stage, IDirect3DBaseTexture9 **out) override {
        const auto i = samplerSlot(stage);
        return i < textureSlots ? textures[i].copy(out) : D3DERR_INVALIDCALL;
    }
    HRESULT SetTexture(DWORD stage, IDirect3DBaseTexture9 *value) override {
        const auto i = samplerSlot(stage);
        if (i >= textureSlots) return D3DERR_INVALIDCALL;
        if (textures[i].get() == value) return D3D_OK;
        textures[i].bind(value);
        state.textures[i] = texture(value);
        return D3D_OK;
    }
    HRESULT GetTextureStageState(DWORD i, D3DTEXTURESTAGESTATETYPE t, DWORD *out) override {
        return i < stageStates.size() && unsigned(t) <= D3DTSS_CONSTANT ? get(out, stageStates[i][t]) : D3DERR_INVALIDCALL;
    }
    HRESULT SetTextureStageState(DWORD i, D3DTEXTURESTAGESTATETYPE t, DWORD v) override {
        if (i >= stageStates.size() || unsigned(t) > D3DTSS_CONSTANT) return D3DERR_INVALIDCALL;
        stageStates[i][t] = v;
        return D3D_OK;
    }
    HRESULT GetSamplerState(DWORD stage, D3DSAMPLERSTATETYPE t, DWORD *out) override {
        const auto i = samplerSlot(stage);
        return i < textureSlots && unsigned(t) <= D3DSAMP_DMAPOFFSET ? get(out, state.samplers[i][t]) : D3DERR_INVALIDCALL;
    }
    HRESULT SetSamplerState(DWORD stage, D3DSAMPLERSTATETYPE t, DWORD v) override {
        const auto i = samplerSlot(stage);
        if (i >= textureSlots || unsigned(t) > D3DSAMP_DMAPOFFSET) return D3DERR_INVALIDCALL;
        state.samplers[i][t] = v;
        return D3D_OK;
    }
    HRESULT ValidateDevice(DWORD *passes) override { return get(passes, DWORD(1)); }
    HRESULT DrawPrimitive(D3DPRIMITIVETYPE type, UINT first, UINT n) override {
        return draw({type, n, int(first)});
    }
    HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE type, INT base, UINT min, UINT vertices, UINT first, UINT n) override {
        return draw({type, n, base, min, vertices, first, true});
    }
    HRESULT DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT n, const void *data, UINT stride) override {
        if (!data || !stride) return D3DERR_INVALIDCALL;
        auto result = draw({type, n, 0, 0, 0, 0, false, data, nullptr, stride});
        SetStreamSource(0, nullptr, 0, 0);
        return result;
    }
    HRESULT DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT min, UINT vertices, UINT n, const void *idx,
                                    D3DFORMAT f, const void *data, UINT stride) override {
        if (!data || !idx || !stride) return D3DERR_INVALIDCALL;
        auto result = draw({type, n, 0, min, vertices, 0, true, data, idx, stride, f});
        SetStreamSource(0, nullptr, 0, 0);
        SetIndices(nullptr);
        return result;
    }

    HRESULT CreateVertexDeclaration(const D3DVERTEXELEMENT9 *decl, IDirect3DVertexDeclaration9 **out) override {
        return create<IDirect3DVertexDeclaration9, Layout>(out, context, decl);
    }
    HRESULT SetVertexDeclaration(IDirect3DVertexDeclaration9 *value) override {
        layout.bind(value);
        state.elements = value ? &static_cast<Layout *>(value)->elements : nullptr;
        fvf = 0;
        return D3D_OK;
    }
    HRESULT GetVertexDeclaration(IDirect3DVertexDeclaration9 **out) override { return layout.copy(out); }
    HRESULT SetStreamSource(UINT i, IDirect3DVertexBuffer9 *value, UINT offset, UINT stride) override {
        if (i >= streams.size()) return D3DERR_INVALIDCALL;
        streams[i].bind(value);
        auto *buffer = value ? &static_cast<Vertices *>(value)->storage : nullptr;
        state.streams[i] = {buffer, offset, stride, state.streams[i].frequency};
        return D3D_OK;
    }
    HRESULT GetStreamSource(UINT i, IDirect3DVertexBuffer9 **out, UINT *offset, UINT *stride) override {
        if (i >= streams.size() || !offset || !stride) return D3DERR_INVALIDCALL;
        *offset = state.streams[i].offset;
        *stride = state.streams[i].stride;
        return streams[i].copy(out);
    }
    HRESULT SetStreamSourceFreq(UINT i, UINT value) override {
        if (i >= streams.size() || !(value & 0x3fffffff)) return D3DERR_INVALIDCALL;
        state.streams[i].frequency = value;
        return D3D_OK;
    }
    HRESULT GetStreamSourceFreq(UINT i, UINT *out) override {
        return i < streams.size() ? get(out, state.streams[i].frequency) : D3DERR_INVALIDCALL;
    }
    HRESULT SetIndices(IDirect3DIndexBuffer9 *value) override {
        indices.bind(value);
        state.indices = value ? &static_cast<Indices *>(value)->storage : nullptr;
        if (value) {
            D3DINDEXBUFFER_DESC d{};
            value->GetDesc(&d);
            state.indexFormat = d.Format;
        }
        return D3D_OK;
    }
    HRESULT GetIndices(IDirect3DIndexBuffer9 **out) override { return indices.copy(out); }

    HRESULT CreateVertexShader(const DWORD *tokens, IDirect3DVertexShader9 **out) override {
        return create<IDirect3DVertexShader9, Vertex>(out, context, tokens);
    }
    HRESULT SetVertexShader(IDirect3DVertexShader9 *value) override {
        vertex.bind(value);
        state.vertex = value ? &static_cast<Vertex *>(value)->program : nullptr;
        return D3D_OK;
    }
    HRESULT GetVertexShader(IDirect3DVertexShader9 **out) override { return vertex.copy(out); }
    HRESULT SetVertexShaderConstantF(UINT i, const float *p, UINT n) override { return constants<0>(state.vs, i, p, n); }
    HRESULT GetVertexShaderConstantF(UINT i, float *p, UINT n) override { return constants<0>(state.vs, i, p, n); }
    HRESULT SetVertexShaderConstantI(UINT i, const int *p, UINT n) override { return constants<1>(state.vs, i, p, n); }
    HRESULT GetVertexShaderConstantI(UINT i, int *p, UINT n) override { return constants<1>(state.vs, i, p, n); }
    HRESULT SetVertexShaderConstantB(UINT i, const BOOL *p, UINT n) override { return constants<2>(state.vs, i, p, n); }
    HRESULT GetVertexShaderConstantB(UINT i, BOOL *p, UINT n) override { return constants<2>(state.vs, i, p, n); }

    HRESULT CreatePixelShader(const DWORD *tokens, IDirect3DPixelShader9 **out) override {
        return create<IDirect3DPixelShader9, Fragment>(out, context, tokens);
    }
    HRESULT SetPixelShader(IDirect3DPixelShader9 *value) override {
        fragment.bind(value);
        state.fragment = value ? &static_cast<Fragment *>(value)->program : nullptr;
        return D3D_OK;
    }
    HRESULT GetPixelShader(IDirect3DPixelShader9 **out) override { return fragment.copy(out); }
    HRESULT SetPixelShaderConstantF(UINT i, const float *p, UINT n) override { return constants<0>(state.ps, i, p, n); }
    HRESULT GetPixelShaderConstantF(UINT i, float *p, UINT n) override { return constants<0>(state.ps, i, p, n); }
    HRESULT SetPixelShaderConstantI(UINT i, const int *p, UINT n) override { return constants<1>(state.ps, i, p, n); }
    HRESULT GetPixelShaderConstantI(UINT i, int *p, UINT n) override { return constants<1>(state.ps, i, p, n); }
    HRESULT SetPixelShaderConstantB(UINT i, const BOOL *p, UINT n) override { return constants<2>(state.ps, i, p, n); }
    HRESULT GetPixelShaderConstantB(UINT i, BOOL *p, UINT n) override { return constants<2>(state.ps, i, p, n); }

    // The campaign uses programmable shaders and explicit vertex layouts.
    // Do not advertise legacy fixed-function or optional query support.
    HRESULT SetFVF(DWORD value) override { fvf = value; return value ? D3DERR_NOTAVAILABLE : D3D_OK; }
    HRESULT GetFVF(DWORD *out) override { return get(out, fvf); }
    HRESULT CreateQuery(D3DQUERYTYPE, IDirect3DQuery9 **out) override {
        if (out) *out = nullptr;
        return D3DERR_NOTAVAILABLE;
    }
    HRESULT SetSoftwareVertexProcessing(BOOL on) override { return on ? D3DERR_NOTAVAILABLE : D3D_OK; }
    BOOL GetSoftwareVertexProcessing() override { return FALSE; }
    HRESULT SetNPatchMode(float value) override { return value != 0 ? D3DERR_NOTAVAILABLE : D3D_OK; }
    float GetNPatchMode() override { return 0; }
    HRESULT SetTransform(D3DTRANSFORMSTATETYPE, const D3DMATRIX *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetTransform(D3DTRANSFORMSTATETYPE, D3DMATRIX *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT MultiplyTransform(D3DTRANSFORMSTATETYPE, const D3DMATRIX *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT SetMaterial(const D3DMATERIAL9 *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetMaterial(D3DMATERIAL9 *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT SetLight(DWORD, const D3DLIGHT9 *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetLight(DWORD, D3DLIGHT9 *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT LightEnable(DWORD, BOOL) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetLightEnable(DWORD, BOOL *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT SetClipPlane(DWORD, const float *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetClipPlane(DWORD, float *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT CreateStateBlock(D3DSTATEBLOCKTYPE, IDirect3DStateBlock9 **) override { return D3DERR_NOTAVAILABLE; }
    HRESULT BeginStateBlock() override { return D3DERR_NOTAVAILABLE; }
    HRESULT EndStateBlock(IDirect3DStateBlock9 **) override { return D3DERR_NOTAVAILABLE; }
    HRESULT SetClipStatus(const D3DCLIPSTATUS9 *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetClipStatus(D3DCLIPSTATUS9 *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT SetPaletteEntries(UINT, const PALETTEENTRY *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetPaletteEntries(UINT, PALETTEENTRY *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT SetCurrentTexturePalette(UINT) override { return D3DERR_NOTAVAILABLE; }
    HRESULT GetCurrentTexturePalette(UINT *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT ProcessVertices(UINT, UINT, UINT, IDirect3DVertexBuffer9 *, IDirect3DVertexDeclaration9 *, DWORD) override { return D3DERR_NOTAVAILABLE; }
    HRESULT DrawRectPatch(UINT, const float *, const D3DRECTPATCH_INFO *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT DrawTriPatch(UINT, const float *, const D3DTRIPATCH_INFO *) override { return D3DERR_NOTAVAILABLE; }
    HRESULT DeletePatch(UINT) override { return D3DERR_NOTAVAILABLE; }
};

} // namespace

HRESULT createDevice(IDirect3D9 *api, D3DDEVICE_CREATION_PARAMETERS info, const D3DPRESENT_PARAMETERS &params,
                     IDirect3DDevice9 **out)
{
    return create<IDirect3DDevice9, Device>(out, api, info, params);
}
} // namespace dao::gfx::game
