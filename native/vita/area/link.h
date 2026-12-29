#pragma once
#include "preset.h"

namespace dao::vita {
bool saveReport(const std::string &directory, AreaId area, bool graphics, const std::string &csv, bool paced = false);
const char *linked(const std::string &directory, Renderer &renderer, Checkpoint previous);
} // namespace dao::vita
