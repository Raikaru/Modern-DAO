#pragma once
#include <cstdint>
#include <string>

namespace dao { namespace port {
// Inputs used by the original install language, updater and diagnostics.
// Empty fields mean the host has no known value. The caller chooses defaults.
struct UpdatePorts
{
    std::uint32_t tcp = 0, udp = 0;
    bool hasTcp = false, hasUdp = false;
};
struct MachineDetails
{
    std::uint32_t cpuMHz = 0;
    std::wstring graphicsRuntime;
};
}} // namespace dao::port
