#pragma once
#include "Port/Machine.h"
#include <windows.h>
#include <psapi.h>

namespace dao { namespace port { namespace machine {
namespace detail {
class MachineKey
{
    HKEY key = nullptr;

  public:
    explicit MachineKey(const wchar_t *path)
    {
        HKEY opened{};
        if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &opened) == ERROR_SUCCESS)
            key = opened;
    }
    MachineKey(const MachineKey &) = delete;
    MachineKey &operator=(const MachineKey &) = delete;
    ~MachineKey() { if (key) ::RegCloseKey(key); }

    bool number(const wchar_t *name, std::uint32_t &out) const
    {
        DWORD type = 0, value = 0, bytes = sizeof(value);
        if (!key || ::RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE *>(&value), &bytes) !=
                        ERROR_SUCCESS || type != REG_DWORD || bytes != sizeof(value))
            return false;
        out = value;
        return true;
    }

    std::wstring text(const wchar_t *name) const
    {
        // Preserve the original 256-byte read limit, even when a vendor
        // installer omitted the terminating wide zero.
        wchar_t buffer[129]{};
        DWORD bytes = sizeof(buffer) - sizeof(wchar_t), type = 0;
        if (!key || ::RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE *>(buffer), &bytes) !=
                        ERROR_SUCCESS || type != REG_SZ || !bytes || bytes % sizeof(wchar_t))
            return {};
        return buffer;
    }
};
constexpr wchar_t gameKey[] = L"SOFTWARE\\BioWare\\Dragon Age";
} // namespace detail

inline std::wstring language()
{
    return detail::MachineKey(detail::gameKey).text(L"Language");
}
inline UpdatePorts ports()
{
    detail::MachineKey key(detail::gameKey);
    UpdatePorts result;
    result.hasTcp = key.number(L"DAUGameTCPPort", result.tcp);
    result.hasUdp = key.number(L"DAUGameUDPPort", result.udp);
    return result;
}
inline MachineDetails details()
{
    MachineDetails result;
    detail::MachineKey(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0").number(L"~MHz", result.cpuMHz);
    result.graphicsRuntime = detail::MachineKey(L"SOFTWARE\\Microsoft\\DirectX").text(L"Version");
    return result;
}
inline double processBytes()
{
    PROCESS_MEMORY_COUNTERS counters{};
    if (!::GetProcessMemoryInfo(::GetCurrentProcess(), &counters, sizeof(counters)))
        return 0;
    return static_cast<double>(counters.WorkingSetSize) + counters.PagefileUsage;
}
inline SYSTEM_INFO processorInfo()
{
    SYSTEM_INFO info{};
    ::GetSystemInfo(&info);
    return info;
}
}}} // namespace dao::port::machine
