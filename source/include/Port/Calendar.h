#pragma once
#include <cstdint>

namespace dao { namespace port { namespace calendar {
struct Date
{
    std::uint16_t year, month, day;
    std::uint16_t hour, minute, second, millisecond;
};

// Offer timestamps are UTC. A grant expires after strictly more than
// 24 hours, independent of the local zone and daylight-saving transitions.
// Retain the precision of the game's original whole-second comparison.
inline bool seconds(const Date &date, std::int64_t &output)
{
    if (!date.year || date.month < 1 || date.month > 12 || !date.day ||
        date.hour > 23 || date.minute > 59 || date.second > 59 || date.millisecond > 999)
        return false;
    constexpr unsigned days[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    const bool leap = date.year % 4 == 0 && (date.year % 100 != 0 || date.year % 400 == 0);
    if (date.day > days[date.month - 1] + (leap && date.month == 2))
        return false;
    const int y = date.year - 1;
    std::int64_t count = y * 365 + y / 4 - y / 100 + y / 400;
    for (unsigned i = 1; i < date.month; ++i)
        count += days[i - 1];
    count += date.day - 1 + (leap && date.month > 2);
    output = ((count * 24 + date.hour) * 60 + date.minute) * 60 + date.second;
    return true;
}
inline bool olderThanDay(const Date &grant, const Date &now)
{
    std::int64_t start, end;
    return seconds(grant, start) && seconds(now, end) && end - start > 86400;
}
}}} // namespace dao::port::calendar
