#pragma once
#include <cstdint>

namespace dao::vita::campaign {
// CCCreatureStats::UpdateRegeneration consumes whole intervals only
// after exceeding the threshold. Switching combat state keeps the
// elapsed time, including a remainder equal to the previous interval.
inline unsigned regenerationPulses(unsigned &elapsed,unsigned delta,bool fighting)
{
    const unsigned period=fighting ? 2000 : 3000;
    const std::uint64_t total=std::uint64_t(elapsed)+delta;
    const auto pulses=total ? (total-1)/period : 0;
    elapsed=unsigned(total-period*pulses);
    return unsigned(pulses);
}
} // namespace dao::vita::campaign
