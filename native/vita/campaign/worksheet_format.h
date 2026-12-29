#pragma once

#include <cstdint>

namespace dao::vita::campaign::worksheet {
constexpr std::uint32_t magic = 0x31475644; // DVG1
constexpr unsigned maxTables = 4096, maxColumns = 2048, maxRows = 500000;
constexpr unsigned maxIndex = 4u << 20, maxText = 1u << 16;
struct Column {
    std::uint32_t hash;
    bool text;
};
} // namespace dao::vita::campaign::worksheet
