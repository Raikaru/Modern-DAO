#pragma once
#include <climits>
#include <cstddef>
#include <string>
#include <windows.h>

namespace dao { namespace port { namespace text {
// Keep Windows replacement behavior for malformed game strings. Explicit
// lengths preserve embedded zeros. The game decides where to use a C string.
inline std::wstring fromUtf8(const char *bytes, std::size_t size)
{
    if (!bytes || !size || size > INT_MAX)
        return {};
    const int length = static_cast<int>(size);
    const int count = ::MultiByteToWideChar(CP_UTF8, 0, bytes, length, nullptr, 0);
    if (count <= 0)
        return {};
    std::wstring result(count, L'\0');
    if (::MultiByteToWideChar(CP_UTF8, 0, bytes, length, &result[0], count) != count)
        return {};
    return result;
}
inline std::string toUtf8(const wchar_t *text, std::size_t size)
{
    if (!text || !size || size > INT_MAX)
        return {};
    const int count = static_cast<int>(size);
    const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, text, count, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0)
        return {};
    std::string result(bytes, '\0');
    if (::WideCharToMultiByte(CP_UTF8, 0, text, count, &result[0], bytes, nullptr, nullptr) != bytes)
        return {};
    return result;
}
// The original debugger uses the local Windows code page, even for a game
// configured with a different UI language.
inline bool writeTag(const wchar_t *input, char *output, std::size_t width)
{
    if (!input || !output || !width || width > INT_MAX)
        return false;
    const int n = static_cast<int>(width);
    return ::WideCharToMultiByte(CP_ACP, 0, input, n, output, n, nullptr, nullptr) == n;
}
inline bool formatNumber(unsigned long locale, const wchar_t *value, int decimals, wchar_t thousands,
                         wchar_t decimal, wchar_t *output, int capacity)
{
    wchar_t groupSeparator[] = {thousands, 0}, decimalSeparator[] = {decimal, 0};
    NUMBERFMTW format{};
    format.NumDigits = decimals;
    format.LeadingZero = 1;
    format.Grouping = 3;
    format.NegativeOrder = 1;
    format.lpThousandSep = groupSeparator;
    format.lpDecimalSep = decimalSeparator;
    return ::GetNumberFormatW(locale, 0, value, &format, output, capacity) > 0;
}
}}} // namespace dao::port::text
