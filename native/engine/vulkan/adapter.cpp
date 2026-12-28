#include "objects.h"
#ifdef DAO_SDL
#include <SDL.h>
#endif

namespace dao::gfx::game {

HRESULT createDevice(IDirect3D9 *, D3DDEVICE_CREATION_PARAMETERS, const D3DPRESENT_PARAMETERS &, IDirect3DDevice9 **);

namespace {
bool displayFormat(D3DFORMAT format)
{
    return format == D3DFMT_X8R8G8B8 || format == D3DFMT_A8R8G8B8;
}

bool valid(UINT adapter, D3DDEVTYPE type)
{
    return !adapter && type == D3DDEVTYPE_HAL;
}

class Adapter final : public Object<IDirect3D9, IID_IDirect3D9> {
    D3DDISPLAYMODE desktop{1280, 800, 60, D3DFMT_X8R8G8B8};
    std::vector<D3DDISPLAYMODE> modes;

    void addMode(UINT w, UINT h, UINT rate) {
        if (w < 800 || h < 600) return;
        for (auto &m : modes) if (m.Width == w && m.Height == h && m.RefreshRate == rate) return;
        modes.push_back({w, h, rate, D3DFMT_X8R8G8B8});
    }
public:
    Adapter() {
#ifdef DAO_SDL
        SDL_DisplayMode m{};
        if (!SDL_GetCurrentDisplayMode(0, &m)) {
            desktop.Width = m.w;
            desktop.Height = m.h;
            if (m.refresh_rate > 0) desktop.RefreshRate = m.refresh_rate;
        }
#endif
        addMode(desktop.Width, desktop.Height, desktop.RefreshRate);
        // Window sizes used by the existing launcher and in-game video menu.
        addMode(800, 600, 60);
        addMode(1024, 768, 60);
        addMode(1280, 720, 60);
        addMode(1280, 800, 60);
#ifdef DAO_SDL
        for (int i = 0, n = SDL_GetNumDisplayModes(0); i < n; ++i) {
            if (!SDL_GetDisplayMode(0, i, &m)) addMode(m.w, m.h, m.refresh_rate > 0 ? m.refresh_rate : 60);
        }
#endif
    }
    HRESULT RegisterSoftwareDevice(void *) override { return D3DERR_NOTAVAILABLE; }
    UINT GetAdapterCount() override { return 1; }
    HRESULT GetAdapterIdentifier(UINT i, DWORD, D3DADAPTER_IDENTIFIER9 *out) override {
        if (i || !out) return D3DERR_INVALIDCALL;
        *out = {};
        std::strcpy(out->Driver, "Vulkan");
        std::strcpy(out->Description, "Modern DAO Vulkan");
        std::strcpy(out->DeviceName, "SDL Display 0");
        return D3D_OK;
    }
    UINT GetAdapterModeCount(UINT i, D3DFORMAT f) override { return !i && f == desktop.Format ? modes.size() : 0; }
    HRESULT EnumAdapterModes(UINT i, D3DFORMAT f, UINT n, D3DDISPLAYMODE *out) override {
        if (!out || n >= GetAdapterModeCount(i, f)) return D3DERR_INVALIDCALL;
        *out = modes[n];
        return D3D_OK;
    }
    HRESULT GetAdapterDisplayMode(UINT i, D3DDISPLAYMODE *out) override {
        if (i || !out) return D3DERR_INVALIDCALL;
        *out = desktop;
        return D3D_OK;
    }
    HRESULT CheckDeviceType(UINT i, D3DDEVTYPE t, D3DFORMAT f, D3DFORMAT back, BOOL windowed) override {
        return valid(i, t) && displayFormat(f) && (displayFormat(back) || (windowed && back == D3DFMT_UNKNOWN))
            ? D3D_OK : D3DERR_NOTAVAILABLE;
    }
    HRESULT CheckDeviceFormat(UINT i, D3DDEVTYPE t, D3DFORMAT, DWORD usage, D3DRESOURCETYPE type, D3DFORMAT f) override {
        if (!valid(i, t)) return D3DERR_NOTAVAILABLE;
        if (type == D3DRTYPE_VERTEXBUFFER && f == D3DFMT_VERTEXDATA) return D3D_OK;
        if (type == D3DRTYPE_INDEXBUFFER && (f == D3DFMT_INDEX16 || f == D3DFMT_INDEX32)) return D3D_OK;
        const auto p = pixelFormat(f);
        if (!p.bytes || (p.depth() != bool(usage & D3DUSAGE_DEPTHSTENCIL))) return D3DERR_NOTAVAILABLE;
        if ((usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_AUTOGENMIPMAP)) && (p.blocked || p.depth()))
            return D3DERR_NOTAVAILABLE;
        if ((usage & (D3DUSAGE_QUERY_SRGBREAD | D3DUSAGE_QUERY_SRGBWRITE)) && !p.srgb) return D3DERR_NOTAVAILABLE;
        return D3D_OK;
    }
    HRESULT CheckDeviceMultiSampleType(UINT i, D3DDEVTYPE t, D3DFORMAT f, BOOL, D3DMULTISAMPLE_TYPE ms, DWORD *levels) override {
        if (!valid(i, t) || ms != D3DMULTISAMPLE_NONE || !pixelFormat(f).bytes) return D3DERR_NOTAVAILABLE;
        if (levels) *levels = 1;
        return D3D_OK;
    }
    HRESULT CheckDepthStencilMatch(UINT i, D3DDEVTYPE t, D3DFORMAT, D3DFORMAT color, D3DFORMAT depth) override {
        return valid(i, t) && pixelFormat(color).bytes && pixelFormat(depth).depth() ? D3D_OK : D3DERR_NOTAVAILABLE;
    }
    HRESULT CheckDeviceFormatConversion(UINT i, D3DDEVTYPE t, D3DFORMAT from, D3DFORMAT to) override {
        return valid(i, t) && displayFormat(from) && displayFormat(to) ? D3D_OK : D3DERR_NOTAVAILABLE;
    }
    HRESULT GetDeviceCaps(UINT i, D3DDEVTYPE t, D3DCAPS9 *out) override {
        if (!valid(i, t) || !out) return D3DERR_NOTAVAILABLE;
        auto &c = *out;
        c = {};
        c.DeviceType = t;
        c.AdapterOrdinal = i;
        c.DevCaps = D3DDEVCAPS_HWTRANSFORMANDLIGHT | D3DDEVCAPS_HWRASTERIZATION | D3DDEVCAPS_DRAWPRIMITIVES2;
        c.Caps2 = D3DCAPS2_DYNAMICTEXTURES | D3DCAPS2_CANAUTOGENMIPMAP;
        c.PresentationIntervals = D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_IMMEDIATE;
        c.VertexShaderVersion = D3DVS_VERSION(3, 0);
        c.PixelShaderVersion = D3DPS_VERSION(3, 0);
        c.MaxVertexShaderConst = 256;
        c.PS20Caps.NumInstructionSlots = 512;
        c.MaxVertexShader30InstructionSlots = c.MaxPixelShader30InstructionSlots = 32768;
        c.MaxStreams = 16;
        c.MaxStreamStride = 2048;
        c.MaxPrimitiveCount = c.MaxVertexIndex = 0xffffff;
        c.NumSimultaneousRTs = 4;
        c.MaxTextureWidth = c.MaxTextureHeight = 8192;
        c.MaxVolumeExtent = 2048;
        c.MaxAnisotropy = 16;
        c.MaxTextureBlendStages = c.MaxSimultaneousTextures = 8;
        c.TextureCaps = D3DPTEXTURECAPS_CUBEMAP | D3DPTEXTURECAPS_VOLUMEMAP | D3DPTEXTURECAPS_MIPMAP |
                        D3DPTEXTURECAPS_MIPCUBEMAP | D3DPTEXTURECAPS_MIPVOLUMEMAP | D3DPTEXTURECAPS_ALPHA;
        c.TextureFilterCaps = c.CubeTextureFilterCaps = c.VolumeTextureFilterCaps =
            D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MAGFPOINT | D3DPTFILTERCAPS_MIPFPOINT |
            D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFLINEAR | D3DPTFILTERCAPS_MIPFLINEAR |
            D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC;
        return D3D_OK;
    }
    HMONITOR GetAdapterMonitor(UINT) override { return nullptr; }
    HRESULT CreateDevice(UINT i, D3DDEVTYPE t, HWND focus, DWORD behavior, D3DPRESENT_PARAMETERS *p,
                         IDirect3DDevice9 **out) override {
        if (!valid(i, t) || !out || !p || p->MultiSampleType != D3DMULTISAMPLE_NONE) return D3DERR_INVALIDCALL;
        if (p->BackBufferFormat == D3DFMT_UNKNOWN) p->BackBufferFormat = desktop.Format;
        if (!p->BackBufferWidth) p->BackBufferWidth = desktop.Width;
        if (!p->BackBufferHeight) p->BackBufferHeight = desktop.Height;
        p->BackBufferCount = 1;
        return createDevice(this, {i, t, focus, behavior}, *p, out);
    }
};
} // namespace
} // namespace dao::gfx::game

extern "C" IDirect3D9 *WINAPI Direct3DCreate9(UINT)
{
    try { return new dao::gfx::game::Adapter; }
    catch (const std::exception &e) { std::fprintf(stderr, "dao-vk adapter: %s\n", e.what()); return nullptr; }
}
