#pragma once
#include "scene.h"

#include <array>
#include <optional>
#include <string_view>

namespace dao::vita {
// Declarative input recording for the linked runner. No paths, free text,
// system buttons, clocks, executable content, or access to other titles.
class Trial {
public:
    static constexpr unsigned maxSegments = 32, maxTicks = 1800;
    static std::optional<Trial> parse(std::string_view line);
    unsigned width() const { return pixels; }
    unsigned height() const { return pixels * 544 / 960; }
    unsigned budget() const { return mib << 20; }
    unsigned actorLimit() const { return limit; }
    bool autoKernel() const { return automatic; }
    bool displayPacer() const { return paced; }
    unsigned ticks() const { return length; }
    std::uint32_t crc() const { return checksum; }
    Input frame(unsigned tick) const;

private:
    struct Segment { unsigned end; Input input; };
    std::array<Segment,maxSegments> spans{};
    unsigned count = 0, length = 0, pixels = 960, mib = 0, limit = 0;
    bool automatic = true, paced = true;
    std::uint32_t checksum = 0;
};
} // namespace dao::vita
