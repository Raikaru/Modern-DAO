#pragma once
#include "Port/Locations.h"
#include <windows.h>
#include <shlobj.h>
#include <vector>

namespace dao { namespace port { namespace paths {
inline std::wstring executable()
{
    // Capacities for GetModuleFileNameW are characters, including the terminator.
    for (DWORD capacity = 512; capacity <= 32768; capacity *= 2)
    {
        std::vector<wchar_t> text(capacity);
        const auto length = ::GetModuleFileNameW(nullptr, text.data(), capacity);
        if (!length)
            break;
        if (length < capacity)
            return std::wstring(text.data(), length);
    }
    return {};
}

inline std::wstring absolute(const wchar_t *name)
{
    if (!name || !*name)
        return {};
    DWORD capacity = ::GetFullPathNameW(name, 0, nullptr, nullptr);
    while (capacity && capacity <= 32768)
    {
        std::vector<wchar_t> text(capacity);
        const auto length = ::GetFullPathNameW(name, capacity, text.data(), nullptr);
        if (!length)
            break;
        if (length < capacity)
            return std::wstring(text.data(), length);
        capacity = length + 1;
    }
    return {};
}

inline std::wstring documents()
{
    wchar_t text[MAX_PATH]{};
    if (::SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, text) == S_OK)
        return text;
    return {};
}
}}} // namespace dao::port::paths
