#pragma once
#include "Port/Calendar.h"
#include <chrono>
#include <ctime>

namespace dao { namespace port { namespace calendar {
inline Date current(bool useLocalTime)
{
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto whole = time_point_cast<std::chrono::seconds>(now);
    const auto instant = system_clock::to_time_t(whole);
    std::tm parts{};
#ifdef _WIN32
    if ((useLocalTime ? ::localtime_s(&parts, &instant) : ::gmtime_s(&parts, &instant)) != 0)
        return {};
#else
    if (!(useLocalTime ? ::localtime_r(&instant, &parts) : ::gmtime_r(&instant, &parts)))
        return {};
#endif
    using Field = std::uint16_t;
    return {Field(parts.tm_year + 1900), Field(parts.tm_mon + 1), Field(parts.tm_mday),
            Field(parts.tm_hour), Field(parts.tm_min), Field(parts.tm_sec),
            Field(duration_cast<milliseconds>(now - whole).count())};
}
inline Date utc() { return current(false); }
inline Date local() { return current(true); }
}}} // namespace dao::port::calendar
