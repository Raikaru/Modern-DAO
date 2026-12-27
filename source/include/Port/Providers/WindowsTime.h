#pragma once
#include "Port/Timing.h"
#include <windows.h>

namespace dao { namespace port {
// Maintain the same epoch as the Windows middleware and the same scheduling
// distinction between Sleep(0) and SwitchToThread. MSVC steady_clock uses QPC.
struct WindowsTime : SteadyTime
{
    static Tick ticks() noexcept { return ::GetTickCount(); }
    static void yield() noexcept { ::SwitchToThread(); }
    static void delay(Tick ms) noexcept { ::Sleep(ms); }
};
}} // namespace dao::port
