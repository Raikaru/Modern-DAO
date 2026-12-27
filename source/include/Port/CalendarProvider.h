#pragma once
#include "Port/Calendar.h"
#if defined(DAO_CALENDAR_PROVIDER_HEADER)
#include DAO_CALENDAR_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsCalendar.h"
#else
#include "Port/Providers/StandardCalendar.h"
#endif
