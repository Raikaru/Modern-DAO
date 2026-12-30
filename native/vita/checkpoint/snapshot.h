#pragma once

#include <cstdint>

namespace dao::vita::adventure {
class Session;
namespace checkpoint {
// Hash committed, gameplay-visible state. Exclude rendering and device timing.
std::uint32_t snapshot(const Session &session);
} // namespace checkpoint
} // namespace dao::vita::adventure
