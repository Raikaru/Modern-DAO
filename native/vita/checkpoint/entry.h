#pragma once

#include "journal.h"

namespace dao::vita::adventure {
class Session;
namespace checkpoint {
// Capture after committing the travel and before registering placements
// and dispatching arrival events. Neither path retains any renderer data.
void captureEntry(Session &session,const std::string &waypoint,Arrival &out) noexcept;
void restoreEntry(Session &session,const Arrival &entry,const std::string &area);
}
} // namespace dao::vita::adventure
