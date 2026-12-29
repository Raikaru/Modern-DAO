#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace dao::gfx::game {
enum class DepthTests { automatic, readOnly, write };

// vkd3d emits single-entry SPIR-V for D3D9 materials. It can introduce a
// discard for alpha testing even if the original shader has no texkill.
// Inspect the translated program and leave unexpected layouts unchanged.
inline bool enableEarlyDepth(std::vector<std::uint32_t> &words, DepthTests tests)
{
    if (tests == DepthTests::automatic || words.size() < 5 || words[0] != 0x07230203) return false;
    constexpr unsigned entryPoint = 15, executionMode = 16, fragment = 4;
    constexpr unsigned upperLeft = 7, earlyTests = 9;
    constexpr unsigned kill = 252, terminate = 4416, demote = 5380;
    std::uint32_t entry = 0;
    std::size_t insertAt = 0;
    for (std::size_t i = 5; i < words.size();) {
        const auto count = words[i] >> 16;
        const auto op = words[i] & 0xffffu;
        if (!count || count > words.size() - i) return false;
        if (op == entryPoint) {
            if (count < 4 || words[i + 1] != fragment || entry) return false;
            entry = words[i + 2];
        } else if (op == executionMode) {
            // Refuse shaders with any additional execution modes, including
            // DepthReplacing and any existing early fragment test directive.
            if (count != 3 || !entry || words[i + 1] != entry || words[i + 2] != upperLeft || insertAt)
                return false;
            insertAt = i + count;
        } else if (tests == DepthTests::write && (op == kill || op == terminate || op == demote)) {
            // Discarding a fragment must also suppress its depth write.
            return false;
        }
        i += count;
    }
    if (!insertAt) return false;
    words.insert(words.begin() + insertAt, {(3u << 16) | executionMode, entry, earlyTests});
    return true;
}
} // namespace dao::gfx::game
