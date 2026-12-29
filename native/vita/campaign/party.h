#pragma once

#include "area.h"
#include "catalog.h"

namespace dao::vita::campaign {
// Bind the active actors and the saved pool, including inactive followers.
// Provide the area's lookup for creatures outside the pool. A live host's
// own hostility state takes precedence over this immutable snapshot.
// The snapshot must outlive every context and dispatch that borrows it.
void bindParty(AreaContext &context, const Snapshot &snapshot,
               std::function<GroupMember(unsigned)> other = {});
} // namespace dao::vita::campaign
