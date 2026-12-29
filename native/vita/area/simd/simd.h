#pragma once
#include <cstdint>

namespace dao::vita {
// Select only between runs, before constructing any Box3D worlds. The
// selector covers four-wide contact solving and convex separating axes.
// Unsupported targets stay scalar even if NEON is requested.
bool neonAvailable();
void selectNeon(bool enabled);
bool usingNeon();

// Number of NEON solver/SAT calls since selection. Size queries do not count.
std::uint64_t neonCalls();
} // namespace dao::vita
