#pragma once

#include <d3d9.h>

namespace D3DDriver
{
struct TextureDepth
{
    IDirect3DSurface9 *surface;
    bool owned;
};

// A colour-only pass can unbind the depth surface while the inventory is
// creating its character preview. Give that preview its own depth buffer
// without replacing the render thread's current binding. On success the
// caller holds one reference, including when sharing the device surface.
inline TextureDepth AcquireTextureDepth(IDirect3DDevice9 *device, unsigned width, unsigned height,
                                        D3DFORMAT format)
{
    IDirect3DSurface9 *depth = 0;
    HRESULT result = device->GetDepthStencilSurface(&depth);
    if (SUCCEEDED(result) && depth)
    {
        D3DSURFACE_DESC desc;
        if (SUCCEEDED(depth->GetDesc(&desc)) && desc.MultiSampleType == D3DMULTISAMPLE_NONE)
            return {depth, false};
        // Preserve the existing single-sample policy for texture targets.
        depth->Release();
        return {0, false};
    }
    if (FAILED(result) && result != D3DERR_NOTFOUND)
        return {0, false};

    depth = 0;
    if (FAILED(device->CreateDepthStencilSurface(width, height, format, D3DMULTISAMPLE_NONE, 0, TRUE, &depth, 0)))
        return {0, false};
    return {depth, depth != 0};
}
} // namespace D3DDriver
