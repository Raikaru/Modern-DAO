#pragma once
#include "Port/Locations.h"
#include <algorithm>
#include <codecvt>
#include <cstdlib>
#include <filesystem>
#include <locale>
#include <system_error>

namespace dao { namespace port { namespace paths {
// Game paths use backslashes even on a POSIX host. Encode the wide path
// explicitly as UTF-8 so the process locale cannot corrupt resource names.
inline std::string utf8(const std::wstring &value)
{
    try
    {
        std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
        return converter.to_bytes(value);
    }
    catch (const std::range_error &)
    {
        return {};
    }
}

inline std::wstring wide(const std::string &value)
{
    try
    {
        std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
        auto result = converter.from_bytes(value);
        return converter.converted() == value.size() ? result : std::wstring{};
    }
    catch (const std::range_error &)
    {
        return {};
    }
}

inline std::string native(const wchar_t *filename)
{
    if (!filename || !*filename)
        return {};
    auto result = utf8(filename);
    std::replace(result.begin(), result.end(), '\\', '/');
    return result;
}
inline std::wstring executable()
{
    std::error_code ec;
    const auto image = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::wstring{} : wide(image.native());
}
inline std::wstring absolute(const wchar_t *filename)
{
    const auto name = native(filename);
    if (name.empty())
        return {};
    std::error_code ec;
    const auto path = std::filesystem::absolute(name, ec);
    return ec ? std::wstring{} : wide(path.lexically_normal().native());
}

inline std::wstring documents()
{
    // The explicit engine write directory still takes priority. This is
    // only the fallback on a host without the Windows known-folder service.
    const char *home = std::getenv("HOME");
    if (!home || *home != '/')
        return {};
    return wide((std::filesystem::path(home) / "Documents").native());
}
}}} // namespace dao::port::paths
