#pragma once

#include "journal.h"

namespace dao::vita::adventure {
struct Files;

namespace checkpoint {
// Compute once when opening an external content set. QA uses the already
// verified release ID. A standalone conversion is fingerprinted in place.
Identity identify(const Files &files,unsigned revision);
} // namespace checkpoint
} // namespace dao::vita::adventure
