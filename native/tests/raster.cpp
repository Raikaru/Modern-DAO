// Deterministic offscreen checks for both software and hardware Vulkan.
// No game data, display server or vendor SDKs are required.
#include "renderer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <stdexcept>

using namespace dao::gfx;

static Geometry plane(unsigned side) {
    Geometry scene;
    for (unsigned y = 0; y <= side; ++y) {
        for (unsigned x = 0; x <= side; ++x) {
            float u = float(x) / side, v = float(y) / side;
            scene.vertices.push_back({2*u-1, 2*v-1, 0, 0.25f+0.5f*u, 0.25f+0.5f*v, 0, 0, 1});
            if (y && x) {
                unsigned b = y * (side + 1) + x, a = b - side - 1;
                scene.indices.insert(scene.indices.end(), {a-1, a, b, a-1, b, b-1});
            }
        }
    }
    // The first texture encodes the expected screen coordinates independently
    // in R and G. The two other materials exercise occlusion and alpha testing.
    scene.textures = {
        {2, 2, {0,0,0,255, 255,0,0,255, 0,255,0,255, 255,255,0,255}},
        {1, 1, {33,88,219,255}},
        {1, 1, {222,0,0,0}}
    };
    return scene;
}

static void verify(Renderer &renderer, unsigned w, unsigned h, unsigned side) {
    renderer.resize(w, h);
    auto scene = plane(side);
    renderer.upload(scene);
    auto n = static_cast<std::uint32_t>(scene.indices.size());
    Frame frame;
    frame.clear = {1, 0, 1, 1};
    frame.draws = {{0, n, 2}, {0, n, 1}, {0, n, 0}};
    auto &front = frame.draws[1].transform.clip;
    front[0] = front[5] = 0.5f;
    front[14] = 0.25f;
    frame.draws[2].transform.clip[14] = 0.875f;
    Image image{};
    renderer.render(frame, &image);
    if (image.width != w || image.height != h || image.rgba.size() != 4u*w*h)
        throw std::runtime_error("Wrong frame extent");
    int maximum = 0;
    unsigned errors = 0;
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            double u = (x + 0.5) / w, v = (y + 0.5) / h;
            bool near = 0.25 <= u && u < 0.75 && 0.25 <= v && v < 0.75;
            int expected[4]{near ? 33 : int(std::round(255*u)), near ? 88 : int(std::round(255*v)),
                            near ? 219 : 0, 255};
            int delta = 0;
            for (unsigned c = 0; c < 4; ++c)
                delta = std::max(delta, std::abs(int(image.rgba[4*(y*w+x)+c]) - expected[c]));
            maximum = std::max(delta, maximum);
            errors += delta > 1;
        }
    }
    std::printf("raster width=%u height=%u triangles=%u pixels=%u max_delta=%d errors=%u\n",
                w, h, n, w*h, maximum, errors);
    if (errors)
        throw std::runtime_error("Unexpected pixel values");
}

static void verifyTerrain(Renderer &renderer) {
    constexpr unsigned size = 32;
    renderer.resize(size, size);
    auto scene = plane(1);
    scene.textures.clear();
    Image atlas{16, 32, {}};
    for (unsigned y = 0; y < 32; ++y) for (unsigned x = 0; x < 16; ++x) {
        const auto layer = x / 8 * 4 + y / 8;
        atlas.rgba.insert(atlas.rgba.end(), {std::uint8_t(14+30*layer), 24, 48, 0});
    }
    scene.textures.push_back(std::move(atlas));
    for (int i = 0; i < 4; ++i) {
        Image select{1, 1, {0, 0, 0, 0}};
        select.rgba[i] = 255;
        scene.textures.push_back(std::move(select));
    }
    scene.textures.push_back({1, 1, {0, 0, 0, 0}});
    renderer.upload(scene);
    Frame frame;
    frame.draws.push_back({0, 6, 0});
    auto &draw = frame.draws.front();
    draw.transform.surface(12, 0, 0);
    for (unsigned layer = 0; layer < 9; ++layer) {
        draw.maps = {layer < 4 ? 1+layer : 5, layer >= 4 ? 1+layer%4 : 5, 0};
        if (layer == 8) draw.maps = {1, 4, 0};
        const int expected = layer == 8 ? 119 : int(14 + 30*layer);
        Image result{};
        renderer.render(frame, &result);
        for (size_t i = 0; i < result.rgba.size(); i += 4)
            if (std::abs(int(result.rgba[i])-expected) > 1 || result.rgba[i+1] != 24 ||
                result.rgba[i+2] != 48 || result.rgba[i+3] != 255)
                throw std::runtime_error("Terrain layer mismatch");
    }
    std::puts("terrain layers=8 mixed=1 errors=0");
}

template<typename Fn> static void mustFail(Fn fn) {
    try {
        fn();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("Invalid scene accepted");
}

int main(int argc, char **argv) try {
    Renderer renderer(32, 32);
    std::printf("adapter=%s vendor=%04x hardware=%d\n", renderer.deviceName().c_str(), renderer.vendor(),
                int(renderer.hardware()));
    if (argc == 2 && std::string(argv[1]) == "--require-t4" &&
        (!renderer.hardware() || renderer.vendor() != 0x10de ||
         renderer.deviceName().find("T4") == std::string::npos))
        throw std::runtime_error("Expected a hardware NVIDIA T4");
    verify(renderer, 257, 193, 1);
    verify(renderer, 1280, 800, 32);
    verify(renderer, 1920, 1080, 128);
    verifyTerrain(renderer);
    auto bad = plane(1);
    bad.indices[0] = UINT32_MAX;
    mustFail([&] { renderer.upload(bad); });
    bad = plane(1);
    bad.textures[0].rgba.pop_back();
    mustFail([&] { renderer.upload(bad); });
    Frame f;
    f.draws.push_back({UINT32_MAX, 3, 0});
    mustFail([&] { renderer.render(f); });
    f.draws[0] = {0, 3, 42};
    mustFail([&] { renderer.render(f); });
    f.draws[0] = {0, 3, 0};
    f.draws[0].maps[2] = 42;
    mustFail([&] { renderer.render(f); });
    std::puts("negative_checks=5 pass");
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "raster: %s\n", e.what());
    return 1;
}
