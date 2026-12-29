#pragma once

namespace dao::vita {
constexpr bool qaPowerReady(int external, int percent)
{
    return external == 1 || (percent >= 50 && percent <= 100);
}
static_assert(qaPowerReady(1, -1) && qaPowerReady(0, 50) && qaPowerReady(0, 100));
static_assert(!qaPowerReady(0, 49) && !qaPowerReady(-1, -1) && !qaPowerReady(0, 101));
} // namespace dao::vita
