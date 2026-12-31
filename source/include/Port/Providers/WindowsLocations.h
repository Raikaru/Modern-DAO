#pragma once
#include "Port/Locations.h"
#include <windows.h>
#include <shlobj.h>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <string>
#include "Port/TextProvider.h"

namespace dao { namespace port { namespace paths {
inline std::string utf8(const std::wstring &value) { return text::toUtf8(value.data(), value.size()); }
inline std::wstring wide(const std::string &value) { return text::fromUtf8(value.data(), value.size()); }
// UTF-8 for libraries that take narrow names. Windows accepts either separator.
inline std::string native(const wchar_t *filename)
{
    return filename && *filename ? utf8(filename) : std::string{};
}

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
