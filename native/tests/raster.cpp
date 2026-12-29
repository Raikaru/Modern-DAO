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

static void verifyBlending(Renderer &renderer) {
    renderer.resize(64, 32);
    auto scene = plane(1);
    scene.textures[0] = {1, 1, {200,160,120,255}};
    scene.textures[1] = {1, 1, {0,0,0,64}};
    renderer.upload(scene);
    Frame frame;
    // The adjacent masked draw must discard. The first translucent draw
    // darkens both halves. A more distant one contributes only at right.
    frame.draws = {{0,6,0}, {0,6,1}, {0,6,1}, {0,6,1}, {0,6,1}};
    frame.draws[0].transform.clip[14] = .75f;
    for (unsigned i = 2; i < frame.draws.size(); ++i)
        frame.draws[i].alphaBlend = true;
    frame.draws[2].transform.clip[14] = .25f;
    frame.draws[3].transform.clip[14] = .5f;
    frame.draws[3].transform.clip[0] = .5f;
    frame.draws[3].transform.clip[12] = .5f;
    frame.draws[4].transform.clip[14] = .875f; // Behind the opaque layer.
    for (bool batch : {false,true}) {
        frame.batch = batch;
        Image result{};
        renderer.render(frame, &result);
        for (unsigned i = 0; i < 64*32; ++i) {
            const int expected = i%64 < 32 ? 150 : 112;
            if (std::abs(int(result.rgba[i*4])-expected) > 1 || result.rgba[i*4+3] != 255)
                throw std::runtime_error("Unexpected depth or alpha blending");
        }
    }
    std::puts("alpha coverage, ordering, batching and depth checks passed");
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

static void verifyFlight(Renderer &r) {
    auto g = plane(1);
    g.textures[0] = {1, 1, {255,255,255,255}};
    r.resize(192, 64);
    r.upload(g);
    r.takeTimings(true);
    Frame f;
    for (int i = 0; i < 3; ++i) {
        Draw d{0, 6, 0};
        d.transform.clip[0] = 1.f / 3;
        d.transform.clip[12] = (i-1) * 2.f / 3;
        d.transform.tint = {0,0,0,0};
        d.transform.tint[i] = 1;
        f.draws.push_back(d);
    }
    Image result{};
    for (unsigned i = 0; i < 96; ++i) {
        if (i % 13 == 5) r.upload(g);
        if (i % 17 == 11) r.resize(192, 64);
        f.batch = (i % 2 == 0);
        for (auto &draw : f.draws) draw.transform.clip[5] = i % 2 ? -1 : 1;
        const bool read = i % 7 == 3 || i == 95;
        r.render(f, read ? &result : nullptr);
        if (read) for (unsigned j = 0; j < 3; ++j)
            for (unsigned k = 0; k < 3; ++k)
                if (result.rgba.at(4*(32*192 + 32 + j*64)+k) != (k == j ? 255 : 0))
                    throw std::runtime_error("Instance transform mismatch");
    }
    auto timing = r.takeTimings(true);
    if (timing.size() != 96) throw std::runtime_error("Incomplete frame timing");
    for (size_t i = 0; i < timing.size(); ++i) {
        auto &t = timing[i];
        if (t.serial != timing[0].serial + i || t.draws != (i%2 ? 3u : 1u) ||
            t.triangles != 6 || t.instances != 3 || t.bindings != 1 ||
            t.waitMs < 0 || t.cpuMs < t.waitMs || !std::isfinite(t.gpuMs))
            throw std::runtime_error("Invalid frame stats");
    }
    f.clear = {0,0,0,1};
    f.draws[0].cull = Cull::frontCCW;
    f.draws[1].cull = Cull::frontCW;
    f.draws[2].cull = Cull::none;
    for (int sign : {1,-1}) {
        for (auto &d : f.draws) d.transform.clip[5] = float(sign);
        r.render(f, &result);
        for (int j = 0; j < 3; ++j) {
            const bool visible = j == 2 || (j == 0 ? sign < 0 : sign > 0);
            if (result.rgba.at(4*(32*192 + 32 + j*64)+j) != (visible ? 255 : 0))
                throw std::runtime_error("Backface selection mismatch");
        }
    }
    std::puts("flight frames=96 resize=5 replace=7 cull=3 errors=0");
}

static void verifyLevels(Renderer &r) {
    r.resize(16, 16);
    auto g = plane(1);
    for (auto &v : g.vertices) {
        v.u *= 128;
        v.v *= 128;
    }
    Frame f;
    f.draws.push_back({0, 6, 0});
    for (auto format : {Format::rgba8, Format::bc1, Format::bc2, Format::bc3}) {
        if (format != Format::rgba8 && !r.supportsBC()) break;
        Image map{4,4,{},format,3};
        for (int level = 0; level < 3; ++level) {
            if (format == Format::rgba8) {
                for (int i = 0; i < (16 >> (level * 2)); ++i)
                    map.rgba.insert(map.rgba.end(), {0, std::uint8_t(level == 2 ? 255 : 0), 0, 255});
            } else {
                if (format != Format::bc1) map.rgba.insert(map.rgba.end(), 8, 255);
                // RGB565 endpoints and the first selector in every texel.
                const unsigned c = level == 2 ? 0x07e0 : 0xf800;
                map.rgba.insert(map.rgba.end(), {std::uint8_t(c),std::uint8_t(c>>8),0,0,0,0,0,0});
            }
        }
        // Pad a short uncompressed texture before the compressed image.
        g.textures = {{1,1,{0,0,0,0}}, map};
        f.draws[0].texture = 1;
        r.upload(g);
        Image result{};
        r.render(f, &result);
        for (size_t i = 0; i < result.rgba.size(); i += 4)
            if (result.rgba[i] || result.rgba[i+1] != 255 || result.rgba[i+2] || result.rgba[i+3] != 255)
                throw std::runtime_error("Mip data mismatch");
        auto usage = r.usage();
        if (usage.mipLevels != 4 || usage.compressedTextures != (format != Format::rgba8) ||
            !usage.geometryBytes || !usage.textureBytes || !usage.targetBytes || !usage.stagingBytes)
            throw std::runtime_error("Invalid allocation stats");
    }
    std::printf("mips levels=3 bc_formats=%d errors=0\n", r.supportsBC() ? 3 : 0);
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
    verifyBlending(renderer);
    verifyFlight(renderer);
    verifyLevels(renderer);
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
    bad = plane(1);
    bad.textures[0].levels = 3;
    mustFail([&] { renderer.upload(bad); });
    bad.textures[0].levels = 0;
    mustFail([&] { renderer.upload(bad); });
    std::puts("negative_checks=7 pass");
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "raster: %s\n", e.what());
    return 1;
}
