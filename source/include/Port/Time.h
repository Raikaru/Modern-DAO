#pragma once
#include "Port/Timing.h"

#if defined(DAO_TIME_PROVIDER_HEADER)
#include DAO_TIME_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsTime.h"
namespace dao { namespace port { using Time = WindowsTime; }}
#else
namespace dao { namespace port { using Time = SteadyTime; }}
#endif
