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
// Validate against the unmodified inputs. Apply after normal inventory
// changes have committed, before publishing script events to their targets.
// Promotion preserves existing object IDs, including equipped item IDs.
void validatePartyUpdate(const AreaEffects &, const Snapshot &, const Inventory &global,
                         const Inventory *placed);
void applyParty(const AreaEffects &, Snapshot &, Inventory &global, Inventory *placed);
} // namespace dao::vita::campaign
