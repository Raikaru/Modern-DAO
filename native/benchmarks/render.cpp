// Headless renderer benchmark. All geometry, textures and poses are synthetic.
// Build with DAO_SYNC_BASELINE against the original synchronous API for A/B runs.
#include "renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <stdexcept>

namespace {
using namespace dao::gfx;
using Clock = std::chrono::steady_clock;
constexpr unsigned width = 1280, height = 800, placements = 1212, groups = 24;
using Samples = std::vector<double>;

double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

Geometry geometry() {
    Geometry g;
    // Twelve two-triangle layers per model, with an alpha-tested mask.
    for (unsigned i = 0; i < 12; ++i) {
        const float l = -0.8f + (i % 4) * 0.39f, t = -0.7f + (i / 4) * 0.46f;
        const auto base = unsigned(g.vertices.size());
        for (unsigned corner = 0; corner < 4; ++corner) {
            const float u = float(corner & 1), v = float(corner >> 1);
            g.vertices.push_back({l + u*0.63f, t + v*0.64f, 0.6f - i*0.01f, u, v, 0, 0, 1});
        }
        g.indices.insert(g.indices.end(), {base,base+1,base+3, base,base+3,base+2});
    }
    for (unsigned i = 0; i < groups; ++i) {
        Image map{128, 128, {}};
        for (int y = -64; y < 64; ++y) for (int x = -64; x < 64; ++x)
            map.rgba.insert(map.rgba.end(), {std::uint8_t(i*7+16), std::uint8_t(200-i*3),
                                           85, std::uint8_t(x*x+y*y < 3100 ? 255 : 0)});
        g.textures.push_back(std::move(map));
    }
    return g;
}

Frame poses(unsigned count, bool batch) {
    Frame f;
    f.draws.reserve(placements);
    for (unsigned i = 0; i < placements; ++i) {
        unsigned n = (i * 631u) % placements;
        Draw d{0, count, i * groups / placements};
        d.transform.clip[0] = 0.023f;
        d.transform.clip[5] = 0.038f;
        d.transform.clip[12] = (float(n % 48) + 0.5f) / 24.0f - 1;
        d.transform.clip[13] = (float(n / 48) + 0.5f) / 13.0f - 1;
        d.transform.tint[3] = 1.f;
        f.draws.push_back(d);
    }
#ifndef DAO_SYNC_BASELINE
    f.batch = batch;
#else
    (void)batch;
#endif
    return f;
}

void report(const char *name, Samples samples) {
    if (samples.empty()) return;
    std::sort(samples.begin(), samples.end());
    auto at = [&](double p) { return samples[size_t(std::ceil(samples.size()*p))-1]; };
    std::printf(" %s_p50_ms=%.5f %s_p95_ms=%.5f", name, at(0.5), name, at(0.95));
    if (samples.size() >= 100) std::printf(" %s_p99_ms=%.5f", name, at(0.99));
    if (samples.size() >= 1000) std::printf(" %s_p999_ms=%.5f", name, at(0.999));
}
} // namespace

int main(int argc, char **argv) try {
    const int frames = argc > 1 ? std::stoi(argv[1]) : 1000;
    if (frames < 1 || frames > 100000) throw std::runtime_error("Frame count outside range");
    bool batch = true, serial = false;
    for (int i = 2; i < argc; ++i) {
        const auto arg = std::string(argv[i]);
        if (arg == "--no-batch") batch = false;
        else if (arg == "--serial") serial = true;
        else throw std::runtime_error("Unrecognized benchmark flag");
    }
    auto g = geometry();
    auto f = poses(unsigned(g.indices.size()), batch);
    const auto init = Clock::now();
    Renderer r(width, height);
    std::printf("adapter=%s hardware=%d init_ms=%.3f\n", r.deviceName().c_str(), int(r.hardware()), elapsed(init));
    const auto loading = Clock::now();
    r.upload(g);
    Image check{};
    r.render(f, &check);
    const double loaded = elapsed(loading);
    uint64_t sum = 0;
    for (size_t i = 0; i < check.rgba.size(); ++i) sum += (1 + i % 239) * check.rgba[i];
    std::printf("first_readback_ms=%.3f pixel_sum=%llu\n", loaded, (unsigned long long)sum);
    for (int i = 0; i < 20; ++i) r.render(f);
    Samples cpu, gpu, wait;
    cpu.reserve(frames);
    gpu.reserve(frames);
    wait.reserve(frames);
    unsigned calls = placements;
#ifndef DAO_SYNC_BASELINE
    r.takeTimings(true);
    auto collect = [&](bool drain) {
        for (auto &t : r.takeTimings(drain)) {
            wait.push_back(t.waitMs);
            if (t.gpuMs >= 0) gpu.push_back(t.gpuMs);
            if (t.instances != placements || t.triangles != placements * 24)
                throw std::runtime_error("Wrong instance or triangle count");
            calls = t.draws;
        }
    };
#endif
    const auto start = Clock::now();
    for (int i = 0; i < frames; ++i) {
        const auto before = Clock::now();
        const float offset = 0.005f * std::sin(0.07f * i);
        for (auto &draw : f.draws) draw.transform.clip[4] = offset;
        if (!r.render(f)) throw std::runtime_error("Offscreen render interrupted");
#ifndef DAO_SYNC_BASELINE
        collect(serial);
#endif
        cpu.push_back(elapsed(before));
    }
#ifndef DAO_SYNC_BASELINE
    collect(true);
    if (wait.size() != size_t(frames)) throw std::runtime_error("Missing frame samples");
#endif
    const double ms = elapsed(start);
    std::printf("render frames=%d draws=%u instances=%u triangles=%u elapsed_ms=%.3f ms_per_frame=%.5f",
                frames, calls, placements, placements*24, ms, ms/frames);
    report("submit", cpu);
    report("gpu", gpu);
    report("wait", wait);
    std::puts("");
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "render benchmark: %s\n", e.what());
    return 1;
}
