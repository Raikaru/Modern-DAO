#pragma once
#include "bench.h"

namespace dao::vita {
enum class Phase : unsigned char {
    clean, startup, loading, upload, firstFrame, playing, linked, physics, render, capture, failure
};

struct Checkpoint {
    Phase phase = Phase::clean;
    AreaId area = AreaId::forest;
    unsigned progress = 0;
};

Checkpoint previousCheckpoint(const std::string &directory);
void checkpoint(const std::string &directory, Phase phase, AreaId area, unsigned percent = 0);
bool saveReport(const std::string &directory, AreaId area, bool graphics, const std::string &csv, bool paced = false);
const char *linked(const std::string &directory, Renderer &renderer, Checkpoint previous);
} // namespace dao::vita
