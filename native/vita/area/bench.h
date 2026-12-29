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

struct Distribution {
    double mean = 0, median = 0, p95 = 0, p99 = 0, worst = 0, slowestPercent = 0;
    unsigned late = 0;
};
Distribution distribution(std::vector<std::uint64_t> samples);
Input benchmarkInput(unsigned frame);

struct Benchmark {
    const std::string &directory;
    std::string run;
    AreaId area;
    std::function<bool()> cancel;
    std::function<void(const char *, int)> progress;
};

// The caller must have released any live Box3D worlds before entering.
// Files, uploads, report formatting and screenshots are outside timed sections.
std::string physicsBenchmark(const Benchmark &job);
std::string graphicsBenchmark(const Benchmark &job, Renderer &renderer);
gfx::Image screenshot(const Benchmark &job, Renderer &renderer);
} // namespace dao::vita
