#pragma once
#include <cstdint>

namespace dao::vita {
// Byte sizes except heapBlocks (free chunks) and allocations (successful
// requests). Unavailable measurements are -1. Sample outside timed work.
struct MemorySample {
    std::int64_t heapUsed = -1, heapFree = -1, heapBlocks = -1, largestFree = -1;
    std::int64_t userFree = -1, cdramFree = -1, phycontFree = -1;
    std::int64_t allocations = -1, allocatedBytes = -1;
};

// On Vita heapFree includes unused space in newlib's fixed heap reservation.
// largestFree is the largest known contiguous raw span, before allocator
// overhead. Allocation totals are cumulative, so subtract two samples for
// request counts and requested bytes during an interval.
MemorySample sampleMemory();
} // namespace dao::vita
