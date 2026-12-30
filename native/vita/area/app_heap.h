#pragma once

namespace dao::vita {
// Restoring a campaign retains the current area until the replayed party
// and its destination pass their save checks. The smaller explorer has
// no second session and can keep its original newlib reservation.
#if defined(DAO_AREA_CAMPAIGN) || defined(DAO_QA_CAMPAIGN)
inline constexpr unsigned appHeapBytes = 192u << 20;
#else
inline constexpr unsigned appHeapBytes = 128u << 20;
#endif
} // namespace dao::vita
