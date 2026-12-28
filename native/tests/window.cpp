#include "renderer.h"
#include <SDL.h>
#include <SDL_vulkan.h>
#include <cstdio>
#include <memory>
#include <stdexcept>

using namespace dao::gfx;

int main() try {
    if (SDL_Init(SDL_INIT_VIDEO) < 0)
        throw std::runtime_error(SDL_GetError());
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("DAO presentation check", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                         512, 320, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE), SDL_DestroyWindow);
    if (!window)
        throw std::runtime_error(SDL_GetError());
    {
        Renderer renderer(512, 320, window.get());
        Geometry scene;
        scene.vertices = {{-1,-1,0, 0,0, 0,0,1}, {1,-1,0, 1,0, 0,0,1}, {0,1,0, .5f,1, 0,0,1}};
        scene.indices = {0, 1, 2};
        scene.textures = {{1, 1, {94, 171, 204, 255}}};
        renderer.upload(scene);
        Frame frame;
        frame.draws.push_back({0, 3, 0});
        for (int width : {512, 820, 640}) {
            SDL_SetWindowSize(window.get(), width, width * 5 / 8);
            bool presented = false;
            for (int attempt = 0; attempt < 20 && !presented; ++attempt) {
                SDL_PumpEvents();
                int w, h;
                SDL_Vulkan_GetDrawableSize(window.get(), &w, &h);
                if (w != width || h != width * 5 / 8) {
                    SDL_Delay(10);
                    continue;
                }
                renderer.resize(w, h);
                bool valid = true;
                for (int n = 0; n < 24 && valid; ++n) {
                    SDL_PumpEvents();
                    valid = renderer.render(frame);
                }
                if (!valid) continue;
                Image readback{};
                if (!renderer.render(frame, &readback))
                    continue;
                auto at = (w * (h / 2) + w / 2) * 4;
                if (readback.width != unsigned(w) || readback.height != unsigned(h) ||
                    readback.rgba.at(at) != 94 || readback.rgba.at(at + 1) != 171 ||
                    readback.rgba.at(at + 2) != 204 || readback.rgba.at(at + 3) != 255)
                    throw std::runtime_error("Window readback mismatch");
                std::printf("presented %dx%d on %s\n", w, h, renderer.deviceName().c_str());
                presented = true;
            }
            if (!presented)
                throw std::runtime_error("Could not present after a resize");
        }
    }
    window.reset();
    SDL_Quit();
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "window: %s\n", e.what());
    SDL_Quit();
    return 1;
}
