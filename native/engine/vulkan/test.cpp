// Synthetic shader-model-3 fixtures. This test needs no retail resources,
// display server or middleware and exercises the same game-facing device.
#include "objects.h"
#include "early_depth.h"
#include "shader_words.h"
#include "../../../source/include/D3DDriver/TextureDepth.h"
#include <cstddef>
#include <cstdlib>

using namespace dao::gfx::game;

namespace {
void expect(bool value, const char *what)
{
    if (!value) throw std::runtime_error(what);
}

void ok(HRESULT status, const char *what)
{
    if (FAILED(status)) throw std::runtime_error(what);
}

using namespace dao::gfx::game::sm3;
constexpr DWORD x = 0, y = 0x55u << D3DSP_SWIZZLE_SHIFT;
constexpr DWORD bone = src(D3DSPR_CONST, 0) | D3DVS_ADDRMODE_RELATIVE;
constexpr DWORD address = src(D3DSPR_ADDR, 0, x);
constexpr DWORD mova = op(D3DSIO_MOVA, 2), mad = op(D3DSIO_MAD, 5);
constexpr DWORD position = operand | D3DDECLUSAGE_POSITION;
constexpr DWORD uv = operand | D3DDECLUSAGE_TEXCOORD;

// Two per-vertex indices address a palette of translations. Deliberately
// put the UV input and output at different registers from the pixel stage.
constexpr DWORD vertexCode[]{
    D3DVS_VERSION(3, 0),
    dcl, position, dst(D3DSPR_INPUT, 0),
    dcl, operand | D3DDECLUSAGE_BLENDWEIGHT, dst(D3DSPR_INPUT, 1),
    dcl, operand | D3DDECLUSAGE_BLENDINDICES, dst(D3DSPR_INPUT, 2),
    dcl, uv, dst(D3DSPR_INPUT, 3),
    dcl, position, dst(D3DSPR_OUTPUT, 0),
    dcl, uv, dst(D3DSPR_OUTPUT, 3),
    mova, dst(D3DSPR_ADDR, 0, D3DSP_WRITEMASK_0), src(D3DSPR_INPUT, 2, x),
    mad, dst(D3DSPR_TEMP, 0), bone, address, src(D3DSPR_INPUT, 1, x), src(D3DSPR_INPUT, 0),
    mova, dst(D3DSPR_ADDR, 0, D3DSP_WRITEMASK_0), src(D3DSPR_INPUT, 2, y),
    mad, dst(D3DSPR_OUTPUT, 0), bone, address, src(D3DSPR_INPUT, 1, y), src(D3DSPR_TEMP, 0),
    mov, dst(D3DSPR_OUTPUT, 3), src(D3DSPR_INPUT, 3),
    D3DSIO_END
};
constexpr DWORD pixelCode[]{
    D3DPS_VERSION(3, 0),
    dcl, uv, dst(D3DSPR_INPUT, 0),
    dcl, operand | D3DSTT_2D, dst(D3DSPR_SAMPLER, 0),
    op(D3DSIO_TEX, 3), dst(D3DSPR_TEMP, 0), src(D3DSPR_INPUT, 0), src(D3DSPR_SAMPLER, 0),
    mov, dst(D3DSPR_COLOROUT, 0), src(D3DSPR_TEMP, 0),
    mov, dst(D3DSPR_COLOROUT, 1), src(D3DSPR_CONST, 0),
    D3DSIO_END
};

struct Corner {
    float position[3];
    float weights[2];
    BYTE indices[4];
    float texcoord[2];
};

constexpr D3DVERTEXELEMENT9 elements[]{
    {0, offsetof(Corner, position), D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
    {0, offsetof(Corner, weights), D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_BLENDWEIGHT, 0},
    {0, offsetof(Corner, indices), D3DDECLTYPE_UBYTE4, 0, D3DDECLUSAGE_BLENDINDICES, 0},
    {0, offsetof(Corner, texcoord), D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0},
    D3DDECL_END()
};

constexpr Corner point(float x, float y)
{
    return {{x, y, .5f}, {.25f, .75f}, {2, 1, 0, 0}, {.5f, .5f}};
}
constexpr Corner quad[]{point(-.2f, .5f), point(.2f, .5f), point(-.2f, -.5f), point(.2f, -.5f)};
constexpr WORD triangles[]{0, 1, 2, 2, 1, 3};


constexpr unsigned width = 100, height = 64;
constexpr DWORD background = 0xff000080, red = 0xffff0000;
struct Fixture {
    Ref<IDirect3D9> adapter;
    Ref<IDirect3DDevice9> device;
    IDirect3DDevice9 *d = nullptr;
    Ref<IDirect3DSurface9> back;
    Ref<IDirect3DSurface9> pixels;
    Ref<IDirect3DTexture9> texture;
    Ref<IDirect3DVertexBuffer9> vertices;
    Ref<IDirect3DIndexBuffer9> indices;

    Fixture() {
        adapter.attach(Direct3DCreate9(D3D_SDK_VERSION));
        expect(adapter.get() != nullptr, "No adapter");
        D3DPRESENT_PARAMETERS params{};
        params.Windowed = TRUE;
        params.SwapEffect = D3DSWAPEFFECT_DISCARD;
        params.BackBufferWidth = width;
        params.BackBufferHeight = height;
        params.BackBufferFormat = D3DFMT_A8R8G8B8;
        params.EnableAutoDepthStencil = TRUE;
        params.AutoDepthStencilFormat = D3DFMT_D24S8;
        ok(adapter.get()->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                       &params, &d), "Create headless device");
        device.attach(d);
        IDirect3DSurface9 *surface{};
        ok(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &surface), "Back buffer");
        back.attach(surface);
        ok(d->CreateOffscreenPlainSurface(width, height, params.BackBufferFormat,
                                          D3DPOOL_SYSTEMMEM, &surface, nullptr), "Readback surface");
        pixels.attach(surface);

        IDirect3DVertexDeclaration9 *declaration{};
        ok(d->CreateVertexDeclaration(elements, &declaration), "Vertex inputs");
        ok(d->SetVertexDeclaration(declaration), "Bind inputs");
        declaration->Release();
        IDirect3DVertexShader9 *vs{};
        IDirect3DPixelShader9 *ps{};
        ok(d->CreateVertexShader(vertexCode, &vs), "Palette shader");
        ok(d->CreatePixelShader(pixelCode, &ps), "Texture shader");
        ok(d->SetVertexShader(vs), "Bind vertex shader");
        ok(d->SetPixelShader(ps), "Bind pixel shader");
        // The campaign destroys its public handles before device teardown.
        expect(vs->Release() == 0 && ps->Release() == 0, "Bound shaders leaked public references");
        ok(d->GetVertexShader(&vs), "Retrieve bound vertex shader");
        expect(vs && vs->Release() == 0, "Vertex shader was lost");
        ok(d->GetPixelShader(&ps), "Retrieve bound fragment shader");
        expect(ps && ps->Release() == 0, "Pixel shader was lost");

        IDirect3DTexture9 *t{};
        ok(d->CreateTexture(1, 1, 1, 0, D3DFMT_A4R4G4B4, D3DPOOL_MANAGED, &t, nullptr), "Tint mask");
        texture.attach(t);
        color(0xff00);
        ok(d->SetTexture(0, t), "Bind tint mask");
        ok(d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE), "Disable culling");
        ok(d->SetRenderState(D3DRS_ZENABLE, FALSE), "Disable depth");

        IDirect3DVertexBuffer9 *vb{};
        ok(d->CreateVertexBuffer(sizeof(quad), D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &vb, nullptr), "Vertices");
        vertices.attach(vb);
        void *data = nullptr;
        ok(vb->Lock(0, 0, &data, 0), "Lock vertices");
        std::memcpy(data, quad, sizeof(quad));
        ok(vb->Unlock(), "Unlock vertices");
        ok(d->SetStreamSource(0, vb, 0, sizeof(Corner)), "Bind vertices");
        IDirect3DIndexBuffer9 *ib{};
        ok(d->CreateIndexBuffer(sizeof(triangles), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16,
                                D3DPOOL_DEFAULT, &ib, nullptr), "Indices");
        indices.attach(ib);
        ok(ib->Lock(0, 0, &data, 0), "Lock indices");
        std::memcpy(data, triangles, sizeof(triangles));
        ok(ib->Unlock(), "Unlock indices");
        ok(d->SetIndices(ib), "Bind indices");
    }

    void color(WORD argb) {
        D3DLOCKED_RECT r{};
        ok(texture.get()->LockRect(0, &r, nullptr, 0), "Lock tint mask");
        std::memcpy(r.pBits, &argb, sizeof(argb));
        ok(texture.get()->UnlockRect(0), "Unlock tint mask");
    }
    void clear() {
        ok(d->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, background, 1, 0), "Clear");
    }
    void pose(float sign) {
        const float offsets[3][4]{{0, 0, 0, 0}, {sign * .8f, 0, 0, 0}, {sign * -.4f, 0, 0, 0}};
        ok(d->SetVertexShaderConstantF(0, &offsets[0][0], 3), "Pose upload");
    }
    void draw() { ok(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 4, 0, 2), "Indexed draw"); }
    void present() { ok(d->Present(nullptr, nullptr, nullptr, nullptr), "Submit"); }
    void read() { ok(d->GetRenderTargetData(back.get(), pixels.get()), "Read rendered image"); }
    DWORD pixel(unsigned x, unsigned y = 32) {
        D3DLOCKED_RECT r{};
        ok(pixels.get()->LockRect(&r, nullptr, D3DLOCK_READONLY), "Lock readback");
        DWORD value{};
        std::memcpy(&value, static_cast<BYTE *>(r.pBits) + y * r.Pitch + x * 4, sizeof(value));
        ok(pixels.get()->UnlockRect(), "Unlock readback");
        return value;
    }
};


void previewDepth(Fixture &f)
{
    IDirect3DSurface9 *current = nullptr;
    ok(f.d->GetDepthStencilSurface(&current), "Default depth binding");
    Ref<IDirect3DSurface9> original;
    original.attach(current);
    auto shared = D3DDriver::AcquireTextureDepth(f.d, width, height, D3DFMT_D24S8);
    expect(!shared.owned && shared.surface == current, "Should share the existing depth surface");
    shared.surface->Release();

    ok(f.d->SetDepthStencilSurface(nullptr), "Start a colour-only pass");
    auto preview = D3DDriver::AcquireTextureDepth(f.d, 256, 512, D3DFMT_D24S8);
    expect(preview.owned && preview.surface, "No depth surface for the character preview");
    Ref<IDirect3DSurface9> local;
    local.attach(preview.surface);
    D3DSURFACE_DESC desc{};
    ok(local.get()->GetDesc(&desc), "Read preview depth description");
    expect(desc.Width == 256 && desc.Height == 512 && desc.Format == D3DFMT_D24S8 &&
           desc.MultiSampleType == D3DMULTISAMPLE_NONE, "Wrong preview depth surface");
    expect(f.d->GetDepthStencilSurface(&current) == D3DERR_NOTFOUND && !current,
           "Creating the preview changed the active depth binding");
    ok(f.d->SetDepthStencilSurface(local.get()), "Bind preview depth");
    ok(f.d->SetDepthStencilSurface(original.get()), "Restore scene depth");
}

void palette(Fixture &f)
{
    // Two frames in flight, then reuse both slots. The last frame draws
    // two poses with separate palette snapshots in one command buffer.
    for (int i = 0; i < 4; ++i) {
        f.clear();
        f.pose(i % 2 ? 1.f : -1.f);
        f.draw();
        f.present();
    }
    f.read();
    expect(f.pixel(25) == background && f.pixel(75) == red, "Weighted pose or ARGB4444 decoding");
    f.clear();
    f.pose(-1);
    f.draw();
    f.pose(1);
    f.draw();
    f.read();
    expect(f.pixel(25) == red && f.pixel(75) == red && f.pixel(50) == background, "Palette was overwritten");
}

void imageChanges(Fixture &f)
{
    auto *d = f.d;
    IDirect3DTexture9 *second{};
    ok(d->CreateTexture(1, 1, 1, 0, D3DFMT_A4R4G4B4, D3DPOOL_MANAGED, &second, nullptr), "Second tint");
    Ref<IDirect3DTexture9> green;
    green.attach(second);
    D3DLOCKED_RECT data{};
    ok(second->LockRect(0, &data, nullptr, 0), "Lock second tint");
    constexpr WORD value = 0xf0f0;
    std::memcpy(data.pBits, &value, sizeof(value));
    ok(second->UnlockRect(0), "Unlock second tint");

    // Each texture uses the same sampler. The first upload of the green
    // image also interrupts the current rendering pass.
    f.clear();
    for (int i = 0; i < 3; ++i) {
        ok(d->SetTexture(0, i == 1 ? second : f.texture.get()), "Switch tint");
        f.pose(float(i - 1));
        f.draw();
    }
    f.read();
    expect(f.pixel(25) == red && f.pixel(50) == 0xff00ff00 && f.pixel(75) == red,
           "Image change with unchanged sampler");
}

void indexSlices(Fixture &f)
{
    auto *d = f.d;
    auto bind = [&](const auto &indices, D3DFORMAT type, DWORD usage) {
        IDirect3DIndexBuffer9 *buffer{};
        ok(d->CreateIndexBuffer(sizeof(indices), usage, type, D3DPOOL_DEFAULT, &buffer, nullptr), "Index slices");
        void *dst{};
        ok(buffer->Lock(0, 0, &dst, 0), "Lock index slices");
        std::memcpy(dst, indices, sizeof(indices));
        ok(buffer->Unlock(), "Unlock index slices");
        ok(d->SetIndices(buffer), "Bind index slices");
        buffer->Release();
    };
    // Draw two quads from nonzero starts, with degenerate triangles
    // before and after each. A stale offset fills the middle or leaves a gap.
    auto draw = [&](unsigned start, float position) {
        f.pose(position);
        ok(d->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, 4, start, 2), "Draw index slice");
    };
    constexpr WORD narrow[]{0, 0, 0, 0, 0, 0, 0, 1, 2, 2, 1, 3, 0, 0, 0, 0, 0, 0};
    constexpr DWORD wide[]{0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 2, 1, 3, 0, 0, 0, 0, 0, 0};
    for (DWORD usage : {DWORD(D3DUSAGE_WRITEONLY), DWORD(D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY)}) {
        f.clear();
        bind(narrow, D3DFMT_INDEX16, usage);
        draw(0, 0);
        draw(6, -1);
        draw(12, 0);
        bind(wide, D3DFMT_INDEX32, usage);
        draw(7, 1);
        draw(13, 0);
        f.read();
        expect(f.pixel(25) == red && f.pixel(75) == red && f.pixel(50) == background, "Rebased index slice");
    }
    ok(d->SetIndices(f.indices.get()), "Restore indices");
}

void separateStreams(Fixture &f)
{
    // One extra stream at a non-dense index supplies only positions.
    // Keep stream 0's stride and the shader pair identical to palette().
    auto *d = f.d;
    constexpr D3DVERTEXELEMENT9 split[]{
        elements[1], elements[2], elements[3], {3, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
        D3DDECL_END()
    };
    IDirect3DVertexDeclaration9 *previous{}, *declaration{};
    ok(d->GetVertexDeclaration(&previous), "Save interleaved inputs");
    ok(d->CreateVertexDeclaration(split, &declaration), "Separate inputs");
    ok(d->SetVertexDeclaration(declaration), "Bind separate inputs");
    declaration->Release();
    float shifted[5][3]{};
    for (unsigned i = 0; i < 4; ++i) {
        std::memcpy(shifted[i + 1], quad[i].position, sizeof(shifted[0]));
        shifted[i + 1][0] += .5f;
    }
    IDirect3DVertexBuffer9 *stream{};
    ok(d->CreateVertexBuffer(sizeof(shifted), D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &stream, nullptr), "Positions");
    void *data{};
    ok(stream->Lock(0, 0, &data, 0), "Lock positions");
    std::memcpy(data, shifted, sizeof(shifted));
    ok(stream->Unlock(), "Unlock positions");
    ok(d->SetStreamSource(3, stream, sizeof(shifted[0]), sizeof(shifted[0])), "Bind offset positions");
    stream->Release();
    f.clear();
    f.pose(0);
    f.draw();
    ok(d->SetVertexDeclaration(previous), "Restore interleaved inputs");
    previous->Release();
    ok(d->SetStreamSource(3, nullptr, 0, 0), "Release positions before submission");
    f.color(0xf0f0);
    f.pose(-1);
    f.draw();
    f.read();
    expect(f.pixel(75) == red && f.pixel(25) == 0xff00ff00 && f.pixel(50) == background,
           "Stale stream, pipeline, or texture after rebinding");
    f.color(0xff00);
}

void materials(Fixture &f)
{
    auto *d = f.d;
    Ref<IDirect3DSurface9> target;
    IDirect3DSurface9 *second{};
    ok(d->CreateRenderTarget(width, height, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &second, nullptr),
       "Auxiliary target");
    target.attach(second);
    ok(d->SetRenderTarget(1, second), "Bind second target");
    const float green[]{0, 1, 0, 1};
    ok(d->SetPixelShaderConstantF(0, green, 1), "Material color");
    f.clear();
    f.pose(0);
    f.draw();
    ok(d->SetRenderTarget(1, nullptr), "Unbind second target");
    ok(d->GetRenderTargetData(second, f.pixels.get()), "Second target readback");
    expect(f.pixel(50) == 0xff00ff00 && f.pixel(25) == background, "Second shader color was lost");

    // Cross two descriptor pool boundaries while alternating pose data.
    // The frame fence must keep the first pose alive until all draws finish.
    f.clear();
    for (int i = 0; i < 1025; ++i) {
        f.pose(i % 2 ? -1.f : 1.f);
        f.draw();
    }
    f.present();
    f.read();
    expect(f.pixel(25) == red && f.pixel(75) == red, "Descriptor pool rollover");
}

void constantRanges(Fixture &f)
{
    constexpr DWORD matrix[]{
        D3DVS_VERSION(3, 0), dcl, position, dst(D3DSPR_INPUT, 0), dcl, position, dst(D3DSPR_OUTPUT, 0),
        op(D3DSIO_M4x4, 3), dst(D3DSPR_OUTPUT, 0), src(D3DSPR_INPUT, 0), src(D3DSPR_CONST, 12), D3DSIO_END
    };
    expect(Program(matrix, std::size(matrix)).floatRegisters == 16, "Matrix omitted its last constant row");
    expect(Program(vertexCode, std::size(vertexCode)).floatRegisters == 256, "Relative palette truncated");
    expect(Program(pixelCode, std::size(pixelCode)).floatRegisters == 1, "Unused constants in short material");

    // Switch to a larger bank with no intervening pixel constant update.
    // The cached upload for the first shader cannot serve the second.
    auto *d = f.d;
    IDirect3DPixelShader9 *original{};
    ok(d->GetPixelShader(&original), "Save material");
    const float left[]{1, 0, 0, 1}, right[]{0, 1, 0, 1};
    ok(d->SetPixelShaderConstantF(0, left, 1), "Low constant");
    ok(d->SetPixelShaderConstantF(187, right, 1), "High constant");
    f.clear();
    for (unsigned reg : {0u, 187u}) {
        const DWORD code[]{D3DPS_VERSION(3, 0), mov, dst(D3DSPR_COLOROUT, 0), src(D3DSPR_CONST, reg), D3DSIO_END};
        IDirect3DPixelShader9 *shader{};
        ok(d->CreatePixelShader(code, &shader), "Create constant material");
        ok(d->SetPixelShader(shader), "Bind constant material");
        shader->Release();
        f.pose(reg ? 1 : -1);
        f.draw();
    }
    f.read();
    expect(f.pixel(25) == red && f.pixel(75) == 0xff00ff00, "Stale uniform range");
    ok(d->SetPixelShader(original), "Restore material");
    original->Release();
}

void earlyDepth(Fixture &f)
{
    using namespace dao::gfx::game;
    Program ps(pixelCode, std::size(pixelCode));
    auto normal = ps.compile(nullptr);
    expect(enableEarlyDepth(normal, DepthTests::write), "Opaque material early depth");
    expect(!enableEarlyDepth(normal, DepthTests::write), "Duplicate early tests");
    ShaderOptions alpha;
    alpha.alphaFunction = D3DCMP_GREATER;
    alpha.alphaReference = 150;
    auto cutout = ps.compile(nullptr, alpha);
    expect(!enableEarlyDepth(cutout, DepthTests::write), "Depth-writing alpha test must stay late");
    expect(enableEarlyDepth(cutout, DepthTests::readOnly), "Read-only depth test");
    auto vertex = Program(vertexCode, std::size(vertexCode)).compile(&ps);
    expect(!enableEarlyDepth(vertex, DepthTests::readOnly), "Vertex shader has no depth tests");

    auto set = [&](D3DRENDERSTATETYPE state, DWORD v) { ok(f.d->SetRenderState(state, v), "Depth state"); };
    f.clear();
    f.pose(0);
    set(D3DRS_ZENABLE, TRUE);
    set(D3DRS_ZFUNC, D3DCMP_LESS);
    set(D3DRS_ZWRITEENABLE, TRUE);
    set(D3DRS_ALPHATESTENABLE, TRUE);
    set(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
    set(D3DRS_ALPHAREF, 150);
    f.color(0x10f0);
    f.draw(); // Discarded. It must leave the depth buffer untouched.
    f.color(0xff00);
    set(D3DRS_ALPHATESTENABLE, FALSE);
    f.draw(); // Opaque red at the exact same depth must pass.
    f.color(0xf0f0);
    set(D3DRS_ZWRITEENABLE, FALSE);
    set(D3DRS_ALPHATESTENABLE, TRUE);
    f.draw(); // Equal depth must fail with the read-only pipeline.
    f.read();
    expect(f.pixel(50) == red, "Depth write leaked across alpha rejection");
    f.color(0xff00);
    set(D3DRS_ALPHATESTENABLE, FALSE);
    set(D3DRS_ZWRITEENABLE, TRUE);
    set(D3DRS_ZENABLE, FALSE);
    set(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
}

void overlay(Fixture &f)
{
    auto *d = f.d;
    auto set = [&](D3DRENDERSTATETYPE state, DWORD v) { ok(d->SetRenderState(state, v), "Overlay state"); };
    f.clear();
    f.pose(0);
    set(D3DRS_STENCILENABLE, TRUE);
    set(D3DRS_STENCILREF, 1);
    set(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
    set(D3DRS_COLORWRITEENABLE, 0);
    set(D3DRS_SCISSORTESTENABLE, TRUE);
    RECT region{48, 20, 53, 42};
    ok(d->SetScissorRect(&region), "Clip UI mask");
    f.draw();

    set(D3DRS_SCISSORTESTENABLE, FALSE);
    set(D3DRS_COLORWRITEENABLE, 15);
    set(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
    set(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    set(D3DRS_ALPHABLENDENABLE, TRUE);
    set(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    set(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    f.color(0x80f0);
    ok(d->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST, 0, 4, 2, triangles, D3DFMT_INDEX16, quad, sizeof(Corner)),
       "Overlay draw");
    f.read();
    const auto value = f.pixel(50);
    expect(f.pixel(44) == background && f.pixel(50, 43) == background, "UI clip leaked");
    expect(((value >> 16) & 255) == 0 && ((value >> 8) & 255) == 136 &&
           (value & 255) >= 59 && (value & 255) <= 60, "Overlay alpha blend");
}
void screenSpace(Fixture &f)
{
    // Like the movie player, leave the last 3D shader bound. Test with a
    // viewport offset and a letterboxed quad in absolute window coordinates.
    constexpr D3DVERTEXELEMENT9 layout[]{
        {0, 0, D3DDECLTYPE_FLOAT4, 0, D3DDECLUSAGE_POSITIONT, 0},
        {0, 16, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0},
        D3DDECL_END()
    };
    const float strip[][6]{
        {24, 16, .5f, 1, 0, 0}, {76, 16, .5f, 1, 1, 0},
        {24, 47, .5f, 1, 0, 1}, {76, 47, .5f, 1, 1, 1}
    };
    f.clear();
    auto *d = f.d;
    ok(d->SetRenderState(D3DRS_STENCILENABLE, FALSE), "End mask");
    ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE), "End blend");
    f.color(0xff00);
    IDirect3DVertexDeclaration9 *decl{};
    ok(d->CreateVertexDeclaration(layout, &decl), "Screen layout");
    ok(d->SetVertexDeclaration(decl), "Bind screen layout");
    decl->Release();
    const D3DVIEWPORT9 viewport{10, 8, 80, 48, 0, 1};
    ok(d->SetViewport(&viewport), "Set screen viewport");
    ok(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, strip, sizeof(strip[0])), "Screen quad");
    f.present();
    f.read();
    expect(f.pixel(24, 16) == red && f.pixel(75, 46) == red && f.pixel(50) == red &&
           f.pixel(23) == background && f.pixel(76) == background && f.pixel(50, 47) == background,
           "Screen quad viewport or pixel centers");
}
} // namespace

int main()
try {
    using dao::gfx::VulkanFrames;
    constexpr auto fifo = VK_PRESENT_MODE_FIFO_KHR;
    constexpr auto immediate = VK_PRESENT_MODE_IMMEDIATE_KHR;
    constexpr auto mailbox = VK_PRESENT_MODE_MAILBOX_KHR;
    expect(VulkanFrames::selectPresentMode(true, {immediate, mailbox, fifo}) == fifo, "VSync");
    expect(VulkanFrames::selectPresentMode(false, {mailbox, fifo, immediate}) == immediate, "Immediate");
    expect(VulkanFrames::selectPresentMode(false, {fifo, mailbox}) == mailbox, "Mailbox fallback");
    expect(VulkanFrames::selectPresentMode(false, {fifo}) == fifo, "FIFO-only surface");
    expect(!Program::length(vertexCode, std::size(vertexCode) - 1), "Truncated shader");
    expect(Program::length(pixelCode, std::size(pixelCode)) == std::size(pixelCode), "Pixel shader size");
    Fixture f;
    previewDepth(f);
    palette(f);
    indexSlices(f);
    imageChanges(f);
    separateStreams(f);
    materials(f);
    constantRanges(f);
    earlyDepth(f);
    overlay(f);
    screenSpace(f);
    std::puts("Campaign Vulkan palette, material, stencil, blending, screen coordinates and readback passed");
    return EXIT_SUCCESS;
} catch (const std::exception &e) {
    std::fprintf(stderr, "Campaign test: %s\n", e.what());
    return EXIT_FAILURE;
}
