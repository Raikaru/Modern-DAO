#pragma once
#include "Port/Adapter.h"
#include <windows.h>
#include <ddraw.h>

namespace dao { namespace port { namespace adapter {
// The D3D9 era quality presets use the smallest positive DirectDraw
// estimate. Load the optional interface only while sampling the adapter.
inline std::uint64_t videoMemoryBytes()
{
    const HMODULE module = ::LoadLibraryW(L"ddraw.dll");
    if (!module)
        return 0;
    using Create = HRESULT (WINAPI *)(GUID *, void **, REFIID, IUnknown *);
    const auto create = reinterpret_cast<Create>(::GetProcAddress(module, "DirectDrawCreateEx"));
    IDirectDraw7 *driver = nullptr;
    DWORD best = 0;
    if (create && ::GetProcAddress(module, "DirectDrawEnumerateExA") &&
        SUCCEEDED(create(nullptr, reinterpret_cast<void **>(&driver), IID_IDirectDraw7, nullptr)))
    {
        driver->SetCooperativeLevel(nullptr, DDSCL_NORMAL);
        constexpr DWORD local = DDSCAPS_LOCALVIDMEM | DDSCAPS_VIDEOMEMORY;
        const DWORD flags[] = {DDSCAPS_PRIMARYSURFACE | DDSCAPS_VIDEOMEMORY,
                               local | DDSCAPS_3DDEVICE | DDSCAPS_TEXTURE,
                               local | DDSCAPS_TEXTURE, local | DDSCAPS_OFFSCREENPLAIN};
        for (const auto flag : flags)
        {
            DWORD total = 0, freeMemory = 0;
            DDSCAPS2 caps{};
            caps.dwCaps = flag;
            if (SUCCEEDED(driver->GetAvailableVidMem(&caps, &total, &freeMemory)) &&
                total && total != 0xffffffffu && (!best || total < best))
                best = total;
        }
        driver->Release();
    }
    ::FreeLibrary(module);
    return best;
}
}}} // namespace dao::port::adapter
