#pragma once
#include "Port/Calendar.h"
#include <windows.h>

namespace dao { namespace port { namespace calendar {
inline Date fields(const SYSTEMTIME &t)
{
    return {t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds};
}
inline Date utc()
{
    SYSTEMTIME now{};
    ::GetSystemTime(&now);
    return fields(now);
}
inline Date local()
{
    SYSTEMTIME now{};
    ::GetLocalTime(&now);
    return fields(now);
}
}}} // namespace dao::port::calendar
