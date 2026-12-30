#pragma once

#include <cstdint>

namespace dao::vita::adventure {
class Session;
namespace checkpoint {
// Hash committed, gameplay-visible state. Exclude rendering and device timing.
inline constexpr unsigned simulationRevision=2;
std::uint32_t snapshot(const Session &session,unsigned revision=simulationRevision);
} // namespace checkpoint
} // namespace dao::vita::adventure
