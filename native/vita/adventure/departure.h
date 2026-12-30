#pragma once

#include "campaign/events.h"
#include <cstdint>
#include <map>

namespace dao::vita::adventure {
// A posted signal normally waits for the next fixed tick. When a script
// sends one and then requests travel in the same tick, its local receiver
// is about to disappear. Only zero-delay work owned by the outgoing area
// may run here. Keep equal-deadline order and leave positive delays intact.
template<class IsLocal>
auto departureSignal(std::multimap<std::uint64_t,campaign::Signal> &posted,
                     std::uint64_t ticks,IsLocal local)
{
    for (auto it=posted.begin();it!=posted.end();++it) {
        if (it->first>ticks && it->first-ticks>1) break;
        const auto &signal=it->second;
        if (!signal.delay && local(signal.recipient)) return it;
    }
    return posted.end();
}
} // namespace dao::vita::adventure
