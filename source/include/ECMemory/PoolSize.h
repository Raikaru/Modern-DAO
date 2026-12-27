#pragma once
#include <stddef.h>

namespace ECMemory
{
// The pools keep 32-bit block lengths and compute rounded sizes and headers
// in that type. Reject an oversized individual request before any arithmetic.
inline bool PoolSizeFits(size_t size, size_t extra = 0)
{
    const size_t maxPayload = 0x7fffffffu;
    return size <= maxPayload && extra <= maxPayload - size;
}
} // namespace ECMemory
