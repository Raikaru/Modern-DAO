#pragma once
#include "hud.h"
#include "memory.h"
#include <functional>
#include <string>

namespace dao::vita {
struct Resolution { unsigned width, height; };
inline constexpr Resolution sizes[] = {{960,544}, {720,408}, {480,272}};
constexpr unsigned physicsSamples = 96, graphicsSamples = 180;
inline constexpr std::uint32_t textureBudget = std::uint32_t(DAO_AREA_TEXTURE_MIB) << 20;
std::uint64_t micros();
struct Clocks {
    int arm = -1, gpu = -1, bus = -1, crossbar = -1;
    int batteryTemp = -1, batteryPercent = -1;
};
Clocks clocks();
// Firmware scheduler ticks are diagnostic, without a conversion to CPU time.
std::int64_t threadTicks();

struct Distribution {
    double mean = 0, median = 0, p95 = 0, p99 = 0, worst = 0, slowestPercent = 0;
    unsigned late = 0;
};
Distribution distribution(std::vector<std::uint64_t> samples);
Input benchmarkInput(unsigned frame);

class Trial;
struct Benchmark {
    const std::string &directory;
    std::string run;
    AreaId area;
    std::function<bool()> cancel;
    std::function<void(const char *, int)> progress;
    const Trial *trial = nullptr;
};

// The caller must have released any live Box3D worlds before entering.
// Files, uploads, report formatting and screenshots are outside timed sections.
std::string physicsBenchmark(const Benchmark &job);
std::string graphicsBenchmark(const Benchmark &job, Renderer &renderer);
// Advance to the requested viewpoint, including view-dependent idle updates.
// The caller supplies a fresh scene and prepares the last frame for display.
void replayPhoto(const Benchmark &job, Scene &scene, Frame &frame, bool walking = false);
gfx::Image screenshot(const Benchmark &job, Renderer &renderer, bool walking = false);
gfx::Image captureFrame(const Benchmark &job, Renderer &renderer, const Frame &frame);
} // namespace dao::vita
