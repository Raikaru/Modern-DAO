// Exercise the same device creation and reset path as the game. Also run
// under the benchmark layer to inspect the modes passed to the Vulkan loader.
#include "objects.h"
#include <SDL.h>

using namespace dao::gfx::game;

namespace {
void ok(HRESULT status, const char *what)
{
    if (FAILED(status)) throw std::runtime_error(what);
}

void checkWindow()
{
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("Campaign VSync test", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                         512, 320, SDL_WINDOW_VULKAN), SDL_DestroyWindow);
    if (!window) throw std::runtime_error(SDL_GetError());
    Ref<IDirect3D9> api;
    api.attach(Direct3DCreate9(D3D_SDK_VERSION));
    if (!api.get()) throw std::runtime_error("Create adapter");

    D3DPRESENT_PARAMETERS p{};
    p.hDeviceWindow = window.get();
    p.Windowed = TRUE;
    p.BackBufferWidth = 512;
    p.BackBufferHeight = 320;
    p.BackBufferFormat = D3DFMT_A8R8G8B8;
    p.SwapEffect = D3DSWAPEFFECT_DISCARD;
    Ref<IDirect3DDevice9> device;
    IDirect3DDevice9 *d = nullptr;
    for (UINT interval : {UINT(D3DPRESENT_INTERVAL_IMMEDIATE), UINT(D3DPRESENT_INTERVAL_DEFAULT),
                          UINT(D3DPRESENT_INTERVAL_IMMEDIATE), UINT(D3DPRESENT_INTERVAL_ONE)}) {
        p.PresentationInterval = interval;
        if (!d) {
            ok(api.get()->CreateDevice(0, D3DDEVTYPE_HAL, window.get(), D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                       &p, &d), "Create device");
            device.attach(d);
        } else {
            ok(d->Reset(&p), "Reset at unchanged resolution");
        }
        for (unsigned i = 0; i != 5; ++i) {
            SDL_PumpEvents();
            ok(d->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff203040, 1, 0), "Clear");
            ok(d->Present(nullptr, nullptr, nullptr, nullptr), "Present");
        }
    }
}
} // namespace

int main() try {
    if (SDL_Init(SDL_INIT_VIDEO) < 0) throw std::runtime_error(SDL_GetError());
    checkWindow();
    SDL_Quit();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "Campaign presentation: %s\n", e.what());
    SDL_Quit();
    return 1;
}
