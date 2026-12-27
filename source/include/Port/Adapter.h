#pragma once
#include <cstdint>

namespace dao { namespace port { namespace adapter {
// Preserve the game's 8, 32 and 64 MiB buckets without wrapping to zero
// near the limit of a 32-bit device query. Zero means no estimate.
constexpr unsigned memoryMiB(std::uint64_t bytes)
{
    constexpr std::uint64_t mib = 1024 * 1024;
    const unsigned step = bytes <= 16 * mib ? 8 : (bytes <= 64 * mib ? 32 : 64);
    const std::uint64_t buckets = bytes / (step * mib) + (bytes % (step * mib) != 0);
    return buckets > 0xffffffffu / step ? 0xffffffffu : static_cast<unsigned>(buckets * step);
}
}}} // namespace dao::port::adapter
