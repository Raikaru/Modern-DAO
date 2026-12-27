#pragma once

#include "Port/LocationProvider.h"
#include <string>
#include <vector>
#include <windows.h>

namespace dao { namespace port {
// Bink 1.x accepts narrow filenames. Resolve the whole path while it is
// still UTF-16. Never change the working directory of the game process.
inline std::string narrowFileName(const wchar_t *path)
{
    const UINT codePage = ::AreFileApisANSI() ? ::GetACP() : ::GetOEMCP();
    const bool unicode = codePage == CP_UTF8 || codePage == 54936;
    const DWORD flags = unicode ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    BOOL replaced = FALSE;
    BOOL *loss = unicode ? nullptr : &replaced;
    const int count = ::WideCharToMultiByte(codePage, flags, path, -1, nullptr, 0, nullptr, loss);
    if (count < 2 || count >= 32768 || replaced)
        return {};
    std::string result(static_cast<std::size_t>(count), '\0');
    if (::WideCharToMultiByte(codePage, flags, path, -1, &result[0], count, nullptr, loss) != count ||
        replaced)
        return {};
    result.pop_back();
    return result;
}

inline std::string moviePath(const wchar_t *path)
{
    const auto full = paths::absolute(path);
    if (full.empty())
        return {};
    auto name = narrowFileName(full.c_str());
    if (!name.empty())
        return name;

    // An existing DOS alias sometimes handles names outside the active
    // code page. If there is no lossless spelling, report an open failure.
    const DWORD shortCapacity = ::GetShortPathNameW(full.c_str(), nullptr, 0);
    if (!shortCapacity || shortCapacity > 32768)
        return {};
    std::vector<wchar_t> alias(shortCapacity);
    const DWORD written = ::GetShortPathNameW(full.c_str(), alias.data(), shortCapacity);
    return written && written < shortCapacity ? narrowFileName(alias.data()) : std::string{};
}
}} // namespace dao::port
