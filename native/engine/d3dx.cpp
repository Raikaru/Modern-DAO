// The runtime loads precompiled shaders and textures. Only the subset of
// legacy D3DX used for those assets and screen captures is required here.
#include <d3dx9.h>
#include <glm/ext/matrix_transform.hpp>
#include <stb/stb_image.h>
#include <stb/stb_image_write.h>
#include <stb/stb_image_resize.h>
#include <stb/stb_dxt.h>
#include "Port/LocationProvider.h"
#include "data/dds.h"
#include <array>
#include <fstream>
#include <memory>
namespace
{
using PixelBytes = std::vector<uint8_t>;
template <class T> struct Release
{
    void operator()(T *p) const
    {
        if (p)
            p->Release();
    }
};
template <class T> using Com = std::unique_ptr<T, Release<T>>;
bool supportedSize(unsigned w, unsigned h)
{
    return w && h && w <= 16384 && h <= 16384 && uint64_t(w) * h <= (1u << 26);
}
unsigned dimension(unsigned request, unsigned original)
{
    return !request || request >= D3DX_DEFAULT_NONPOW2 ? original : request;
}
bool rgba(const void *data, UINT bytes, PixelBytes &pixels, unsigned &w, unsigned &h)
{
    if (!data || bytes < 4 || bytes > INT_MAX)
        return false;
    auto *p = static_cast<const uint8_t *>(data);
    if (!memcmp(p, "DDS ", 4))
    {
        try
        {
            auto image = dao::data::decodeDds({p, bytes}, true, 8192);
            w = image.width;
            h = image.height;
            pixels = std::move(image.rgba);
            return supportedSize(w, h) && pixels.size() >= size_t(w) * h * 4;
        }
        catch (const std::exception &)
        {
            return false;
        }
    }
    int x = 0, y = 0, n;
    if (!stbi_info_from_memory(p, bytes, &x, &y, &n) || !supportedSize(x, y))
        return false;
    std::unique_ptr<uint8_t, decltype(&stbi_image_free)> src(stbi_load_from_memory(p, bytes, &x, &y, &n, 4),
                                                             stbi_image_free);
    if (!src)
        return false;
    w = x;
    h = y;
    pixels.assign(src.get(), src.get() + size_t(w) * h * 4);
    return true;
}
struct Readback
{
    Com<IDirect3DSurface9> staging;
    IDirect3DSurface9 *locked = nullptr;
    D3DLOCKED_RECT rect{};
    D3DSURFACE_DESC desc{};
    ~Readback()
    {
        if (locked)
            locked->UnlockRect();
    }
    bool read(IDirect3DSurface9 *surf)
    {
        if (!surf || FAILED(surf->GetDesc(&desc)) || !supportedSize(desc.Width, desc.Height))
            return false;
        if (FAILED(surf->LockRect(&rect, nullptr, D3DLOCK_READONLY)))
        {
            IDirect3DDevice9 *device = nullptr;
            if (FAILED(surf->GetDevice(&device)))
                return false;
            Com<IDirect3DDevice9> d(device);
            IDirect3DSurface9 *cpu = nullptr;
            if (FAILED(d->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &cpu,
                                                      nullptr)))
                return false;
            staging.reset(cpu);
            if (FAILED(d->GetRenderTargetData(surf, cpu)) ||
                FAILED(cpu->LockRect(&rect, nullptr, D3DLOCK_READONLY)))
                return false;
            surf = cpu;
        }
        locked = surf;
        return rect.Pitch > 0;
    }
    const uint8_t *row(unsigned y) const
    {
        return static_cast<uint8_t *>(rect.pBits) + y * size_t(rect.Pitch);
    }
    PixelBytes pixels()
    {
        if (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8 && desc.Format != D3DFMT_A8B8G8R8)
            return {};
        PixelBytes out(size_t(desc.Width) * desc.Height * 4);
        for (unsigned y = 0; y < desc.Height; ++y)
        {
            auto *dst = out.data() + size_t(desc.Width) * 4 * y;
            memcpy(dst, row(y), desc.Width * 4);
            for (unsigned i = 0; i < desc.Width; i++, dst += 4)
            {
                if (desc.Format != D3DFMT_A8B8G8R8)
                    std::swap(dst[0], dst[2]);
                if (desc.Format == D3DFMT_X8R8G8B8)
                    dst[3] = 255;
            }
        }
        return out;
    }
};
} // namespace
D3DXMATRIX *WINAPI D3DXMatrixLookAtLH(D3DXMATRIX *out, const D3DXVECTOR3 *p, const D3DXVECTOR3 *at,
                                      const D3DXVECTOR3 *up)
{
    if (!out || !p || !at || !up)
        return nullptr;
    auto v = [](const D3DXVECTOR3 *a) { return glm::vec3(a->x, a->y, a->z); };
    auto m = glm::lookAtLH(v(p), v(at), v(up));
    memcpy(out, &m, sizeof(m));
    return out;
}
HRESULT WINAPI D3DXCreateTexture(IDirect3DDevice9 *d, UINT w, UINT h, UINT m, DWORD flags, D3DFORMAT f, D3DPOOL p,
                                 IDirect3DTexture9 **t)
{
    return d ? d->CreateTexture(w, h, m, flags, f, p, t, nullptr) : D3DERR_INVALIDCALL;
}
HRESULT WINAPI D3DXCreateTextureFromFileInMemoryEx(IDirect3DDevice9 *d, const void *input, UINT size, UINT w,
                                                   UINT h, UINT levels, DWORD flags, D3DFORMAT fmt, D3DPOOL pool,
                                                   DWORD, DWORD, D3DCOLOR, D3DXIMAGE_INFO *, PALETTEENTRY *,
                                                   IDirect3DTexture9 **out)
{
    if (!d || !out)
        return D3DERR_INVALIDCALL;
    *out = nullptr;
    if (levels != 1 || (fmt != D3DFMT_UNKNOWN && fmt != D3DFMT_A8R8G8B8))
        return D3DERR_NOTAVAILABLE;
    PixelBytes pixels;
    unsigned x, y;
    if (!rgba(input, size, pixels, x, y))
        return D3DERR_INVALIDCALL;
    w = dimension(w, x);
    h = dimension(h, y);
    if (!supportedSize(w, h))
        return D3DERR_INVALIDCALL;
    if (w != x || h != y)
    {
        PixelBytes scaled(w * h * 4);
        if (!stbir_resize_uint8(pixels.data(), x, y, 0, scaled.data(), w, h, 0, 4))
            return E_FAIL;
        pixels.swap(scaled);
    }
    for (size_t i = 0; i < pixels.size(); i += 4)
        std::swap(pixels[i], pixels[i + 2]);
    IDirect3DTexture9 *raw = nullptr;
    HRESULT hr = d->CreateTexture(w, h, 1, flags, D3DFMT_A8R8G8B8, pool, &raw, nullptr);
    if (FAILED(hr))
        return hr;
    Com<IDirect3DTexture9> texture(raw);
    D3DLOCKED_RECT dest{};
    if (FAILED(hr = raw->LockRect(0, &dest, nullptr, 0)))
        return hr;
    for (unsigned i = 0; i < h; i++)
        memcpy(static_cast<uint8_t *>(dest.pBits) + i * dest.Pitch, pixels.data() + 4 * i * w, 4 * w);
    if (FAILED(hr = raw->UnlockRect(0)))
        return hr;
    *out = texture.release();
    return S_OK;
}
HRESULT WINAPI D3DXCreateVolumeTextureFromFileInMemoryEx(IDirect3DDevice9 *d, const void *input, UINT size, UINT w,
                                                         UINT h, UINT depth, UINT levels, DWORD flags,
                                                         D3DFORMAT fmt, D3DPOOL pool, DWORD, DWORD, D3DCOLOR,
                                                         D3DXIMAGE_INFO *, PALETTEENTRY *,
                                                         IDirect3DVolumeTexture9 **out)
{
    if (!d || !out)
        return D3DERR_INVALIDCALL;
    *out = nullptr;
    if (!input || size < 128 || memcmp(input, "DDS ", 4))
        return D3DERR_INVALIDCALL;
    dao::data::View file{static_cast<const uint8_t *>(input), size};
    const auto dx = file.word(16), dy = file.word(12), dz = file.word(24);
    w = dimension(w, dx);
    h = dimension(h, dy);
    depth = dimension(depth, dz);
    if (!supportedSize(w, h) || depth < 1 || depth > 2048 || w != dx || h != dy || depth != dz)
        return D3DERR_INVALIDCALL;
    levels = dimension(levels, std::max(1u, file.word(28)));
    if (levels > 16)
        return D3DERR_INVALIDCALL;
    unsigned stride = 0;
    if (fmt == D3DFMT_A8R8G8B8 || fmt == D3DFMT_X8R8G8B8 || fmt == D3DFMT_A8B8G8R8)
        stride = 4;
    else if (fmt == D3DFMT_A8 || fmt == D3DFMT_L8)
        stride = 1;
    if (!stride || file.word(88) != stride * 8 || uint64_t(w) * h * depth * stride > size - 128)
        return D3DERR_NOTAVAILABLE;
    IDirect3DVolumeTexture9 *raw = nullptr;
    HRESULT hr = d->CreateVolumeTexture(w, h, depth, levels, flags, fmt, pool, &raw, nullptr);
    if (FAILED(hr))
        return hr;
    Com<IDirect3DVolumeTexture9> vol(raw);
    size_t offset = 128;
    for (unsigned i = 0; i < levels; i++)
    {
        if (size - offset < uint64_t(w) * h * depth * stride)
            return D3DERR_INVALIDCALL;
        D3DLOCKED_BOX dest{};
        if (FAILED(hr = raw->LockBox(i, &dest, nullptr, 0)))
            return hr;
        for (unsigned z = 0; z < depth; z++)
            for (unsigned y = 0; y < h; y++)
            {
                memcpy(static_cast<uint8_t *>(dest.pBits) + z * dest.SlicePitch + y * dest.RowPitch,
                       file.p + offset, w * stride);
                offset += w * stride;
            }
        if (FAILED(hr = raw->UnlockBox(i)))
            return hr;
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
        depth = std::max(1u, depth / 2);
    }
    *out = vol.release();
    return S_OK;
}

HRESULT WINAPI D3DXLoadSurfaceFromSurface(IDirect3DSurface9 *dst, const PALETTEENTRY *, const RECT *dr,
                                          IDirect3DSurface9 *src, const PALETTEENTRY *, const RECT *sr, DWORD,
                                          D3DCOLOR)
{
    Readback r;
    D3DSURFACE_DESC d{};
    if (!dst || dr || sr || FAILED(dst->GetDesc(&d)) || !r.read(src) || d.Format != D3DFMT_DXT1 ||
        d.Width != r.desc.Width || d.Height != r.desc.Height)
        return D3DERR_INVALIDCALL;
    const auto pixels = r.pixels();
    if (pixels.empty())
        return D3DERR_NOTAVAILABLE;
    D3DLOCKED_RECT lock{};
    if (FAILED(dst->LockRect(&lock, nullptr, D3DLOCK_DISCARD)))
        return E_FAIL;
    for (unsigned y = 0; y < d.Height; y += 4)
    {
        auto *block = static_cast<uint8_t *>(lock.pBits) + size_t(y / 4) * lock.Pitch;
        for (unsigned x = 0; x < d.Width; x += 4, block += 8)
        {
            std::array<uint8_t, 64> tile;
            for (unsigned j = 0; j < 4; j++)
                for (unsigned i = 0; i < 4; i++)
                {
                    unsigned px = std::min(d.Width - 1, x + i), py = std::min(d.Height - 1, y + j);
                    memcpy(tile.data() + 16 * j + 4 * i, pixels.data() + 4 * (py * d.Width + px), 4);
                }
            stb_compress_dxt_block(block, tile.data(), 0, STB_DXT_NORMAL);
        }
    }
    return dst->UnlockRect();
}
HRESULT WINAPI D3DXSaveSurfaceToFileW(const WCHAR *name, D3DXIMAGE_FILEFORMAT format, IDirect3DSurface9 *src,
                                      const PALETTEENTRY *, const RECT *rect)
{
    const auto path = dao::port::paths::native(name);
    Readback r;
    if (path.empty() || !r.read(src))
        return E_FAIL;
    unsigned w = r.desc.Width, h = r.desc.Height;
    if (format == D3DXIFF_DDS && r.desc.Format == D3DFMT_DXT1 && !rect)
    {
        std::array<uint32_t, 32> hdr{};
        const unsigned pitch = ((w + 3) / 4) * 8, rows = (h + 3) / 4;
        hdr[0] = 0x20534444;
        hdr[1] = 124;
        hdr[2] = 0x81007;
        hdr[3] = h;
        hdr[4] = w;
        hdr[5] = rows * pitch;
        hdr[19] = 32;
        hdr[20] = 4;
        hdr[21] = D3DFMT_DXT1;
        hdr[27] = 0x1000;
        std::ofstream f(path, std::ios::binary);
        f.write(reinterpret_cast<char *>(hdr.data()), sizeof(hdr));
        for (unsigned y = 0; y < rows; ++y)
            f.write(reinterpret_cast<const char *>(r.row(y)), pitch);
        f.close();
        return f ? S_OK : E_FAIL;
    }
    auto pixels = r.pixels();
    if (pixels.empty())
        return D3DERR_NOTAVAILABLE;
    if (rect)
    {
        if (rect->left < 0 || rect->top < 0 || rect->right <= rect->left || rect->bottom <= rect->top ||
            unsigned(rect->right) > w || unsigned(rect->bottom) > h)
            return D3DERR_INVALIDCALL;
        const unsigned x = rect->right - rect->left, y = rect->bottom - rect->top;
        for (unsigned i = 0; i < y; ++i)
            memmove(pixels.data() + i * x * 4, pixels.data() + ((rect->top + i) * w + rect->left) * 4, x * 4);
        w = x;
        h = y;
    }
    switch (format)
    {
    case D3DXIFF_PNG:
        return stbi_write_png(path.c_str(), w, h, 4, pixels.data(), w * 4) ? S_OK : E_FAIL;
    case D3DXIFF_JPG:
        return stbi_write_jpg(path.c_str(), w, h, 4, pixels.data(), 90) ? S_OK : E_FAIL;
    case D3DXIFF_TGA:
        return stbi_write_tga(path.c_str(), w, h, 4, pixels.data()) ? S_OK : E_FAIL;
    case D3DXIFF_BMP:
        return stbi_write_bmp(path.c_str(), w, h, 4, pixels.data()) ? S_OK : E_FAIL;
    default:
        return D3DERR_NOTAVAILABLE;
    }
}
HRESULT WINAPI D3DXSaveTextureToFileW(const WCHAR *name, D3DXIMAGE_FILEFORMAT format, IDirect3DBaseTexture9 *tex,
                                      const PALETTEENTRY *p)
{
    if (!tex || tex->GetType() != D3DRTYPE_TEXTURE)
        return D3DERR_INVALIDCALL;
    IDirect3DSurface9 *surf = nullptr;
    if (FAILED(static_cast<IDirect3DTexture9 *>(tex)->GetSurfaceLevel(0, &surf)))
        return E_FAIL;
    Com<IDirect3DSurface9> owner(surf);
    return D3DXSaveSurfaceToFileW(name, format, surf, p, nullptr);
}
// These are authoring paths. Retail data ships compiled bytecode.
HRESULT WINAPI D3DXCompileShaderFromFileW(const WCHAR *, const D3DXMACRO *, ID3DXInclude *, const char *,
                                          const char *, DWORD, ID3DXBuffer **code, ID3DXBuffer **err,
                                          ID3DXConstantTable **table)
{
    if (code)
        *code = nullptr;
    if (err)
        *err = nullptr;
    if (table)
        *table = nullptr;
    fputs("HLSL source compilation is unavailable.\n", stderr);
    return D3DERR_NOTAVAILABLE;
}
HRESULT WINAPI D3DXLoadMeshFromXW(const WCHAR *, DWORD, IDirect3DDevice9 *, ID3DXBuffer **a, ID3DXBuffer **m,
                                  ID3DXBuffer **e, DWORD *num, ID3DXMesh **mesh)
{
    if (a)
        *a = nullptr;
    if (m)
        *m = nullptr;
    if (e)
        *e = nullptr;
    if (num)
        *num = 0;
    if (mesh)
        *mesh = nullptr;
    fputs("DirectX .x mesh import is unavailable.\n", stderr);
    return D3DERR_NOTAVAILABLE;
}
HRESULT WINAPI D3DXCreateEffect(IDirect3DDevice9 *, const void *, UINT, const D3DXMACRO *, ID3DXInclude *, DWORD,
                                ID3DXEffectPool *, ID3DXEffect **effect, ID3DXBuffer **err)
{
    if (effect)
        *effect = nullptr;
    if (err)
        *err = nullptr;
    fputs("DirectX effect source compilation is unavailable.\n", stderr);
    return D3DERR_NOTAVAILABLE;
}
