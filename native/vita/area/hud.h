#pragma once
#include "scene.h"

namespace dao::vita {

struct Overlay {
    enum class Mode { minimal, controls, timings, hidden };
    Mode mode = Mode::minimal;
    unsigned width = 720, height = 408;
    float fps = 0, frameMs = 0, waitMs = 0, tickMs = 0;
    const char *run = nullptr;
    texture_cache::Stats cache{};
    unsigned targetHz = 30;
};

// All UI coordinates refer to the physical screen, regardless of world scale.
void drawHud(Frame &frame, const Scene &scene, const Overlay &data);
void drawCharacterPreview(Frame &frame,unsigned index,unsigned count);
void drawPage(Frame &frame, const char *title, const char *detail,
              const char *hint, const char *footer, int progress = -1);
} // namespace dao::vita
