// Smoke test for the game-facing Win64 DX9, D3DX and DirectInput interfaces.
#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <d3d9.h>
#include <d3dx9math.h>
#include <dinput.h>
#include <wrl/client.h>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <cstring>
using Microsoft::WRL::ComPtr;
static_assert(sizeof(void *) == 8, "This test requires a Win64 process");

#define EXPECT_HR(expr) do { const HRESULT hr = (expr); if (FAILED(hr)) { \
    std::fprintf(stderr, "%s failed (HRESULT %08lx)\n", #expr, static_cast<unsigned long>(hr)); return 10; \
    } } while (false)

static int graphics(HWND window)
{
    ComPtr<IDirectInput8W> input;
    EXPECT_HR(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION,
                                IID_IDirectInput8W, reinterpret_cast<void **>(input.GetAddressOf()), nullptr));
    std::puts("DirectInput8Create succeeded");
    D3DXVECTOR3 eye(0.f, 0.f, -3.f), target(0.f, 0.f, 0.f), up(0.f, 1.f, 0.f);
    D3DXMATRIX view;
    if (!D3DXMatrixLookAtLH(&view, &eye, &target, &up) || view._43 != 3.f || view._44 != 1.f)
        return 11;
    std::puts("D3DXMatrixLookAtLH returned the expected left-handed view matrix");
    ComPtr<IDirect3D9> d3d;
    d3d.Attach(Direct3DCreate9(D3D_SDK_VERSION));
    if (!d3d) return 12;
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.hDeviceWindow = window;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    ComPtr<IDirect3DDevice9> device;
    EXPECT_HR(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window,
                                D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &device));
    const DWORD color = D3DCOLOR_XRGB(0x23, 0x57, 0x91);
    EXPECT_HR(device->Clear(0, nullptr, D3DCLEAR_TARGET, color, 1.f, 0));
    ComPtr<IDirect3DSurface9> back, readback;
    EXPECT_HR(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back));
    EXPECT_HR(device->CreateOffscreenPlainSurface(64, 64, pp.BackBufferFormat, D3DPOOL_SYSTEMMEM,
                                                  &readback, nullptr));
    EXPECT_HR(device->GetRenderTargetData(back.Get(), readback.Get()));
    D3DLOCKED_RECT map{};
    EXPECT_HR(readback->LockRect(&map, nullptr, D3DLOCK_READONLY));
    int different = 0;
    for (int y = 0; y < 64; ++y) {
        const auto *row = static_cast<const unsigned char *>(map.pBits) + y * map.Pitch;
        for (int x = 0; x < 64; ++x) {
            std::uint32_t sample = 0;
            std::memcpy(&sample, row + x * 4, sizeof(sample));
            different += ((sample ^ color) & 0x00ffffffu) != 0;
        }
    }
    EXPECT_HR(readback->UnlockRect());
    if (different) return 13;
    EXPECT_HR(device->Present(nullptr, nullptr, nullptr, nullptr));
    std::puts("Direct3D 9 created a device, cleared, read all 4096 pixels correctly and presented");
    return 0;
}

int main()
{
    HWND window = CreateWindowExW(0, L"STATIC", L"DAO Win64 graphics test", WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 128, 128, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    if (!window) return 1;
    const int result = graphics(window);
    DestroyWindow(window);
    return result;
}
