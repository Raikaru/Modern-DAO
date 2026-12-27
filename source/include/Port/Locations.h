#pragma once
#include <string>
namespace dao { namespace port { namespace paths {
inline std::wstring parentDirectory(const std::wstring &filename)
{
    const auto end = filename.find_last_of(L"\\/");
    if (end == std::wstring::npos)
        return {};
    // Retain the separator for both a drive root and a Unix root.
    const auto length = end == 0 || (end == 2 && filename[1] == L':') ? end + 1 : end;
    return filename.substr(0, length);
}
}}} // namespace dao::port::paths
