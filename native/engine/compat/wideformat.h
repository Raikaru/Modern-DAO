#pragma once
#include <cstdarg>
#include <cwchar>
#include <string>
#include <vector>

namespace dao::port::text
{
// Convert MSVCRT wide formatting to ISO wide printf. In particular %s
// means wchar_t * on Windows and char * on a Unix host.
inline std::wstring wideFormat(const wchar_t *p)
{
    std::wstring out;
    if (!p)
        return out;
    while (*p)
    {
        auto ch = *p++;
        out += ch;
        if (ch != L'%' || !*p)
            continue;
        if (*p == L'%')
        {
            out += *p++;
            continue;
        }
        while (*p && wcschr(L"-+ #0.123456789*$", *p))
            out += *p++;
        if (!*p)
            break;
        const auto *len = p;
        if (*p == L'I')
        {
            ++p;
            if (p[0] == L'6' && p[1] == L'4')
            {
                out += L"ll";
                p += 2;
            }
            else if (p[0] == L'3' && p[1] == L'2')
                p += 2;
            else
                out += L'z';
        }
        else if (*p == L'w')
        {
            ++p;
            out += L'l';
        }
        else if (wcschr(L"hljztL", *p))
        {
            const wchar_t modifier = *p++;
            if (modifier != L'h' || (*p != L's' && *p != L'c' && *p != L'S' && *p != L'C'))
                out += modifier;
            if ((modifier == L'h' || modifier == L'l') && *p == modifier)
                out += *p++;
        }
        if (!*p)
            break;
        if ((*p == L's' || *p == L'c') && p == len)
            out += L'l';
        out += *p == L'S' ? L's' : *p == L'C' ? L'c' : *p;
        ++p;
    }
    return out;
}
inline int formatWide(wchar_t *dst, size_t n, const wchar_t *fmt, va_list args)
{
    const auto converted = wideFormat(fmt);
    if (!dst || !n)
        return -1;
    int ret = std::vswprintf(dst, n, converted.c_str(), args);
    if (ret < 0)
        dst[n - 1] = 0;
    return ret;
}
inline int printWide(wchar_t *dst, size_t n, const wchar_t *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int result = formatWide(dst, n, fmt, args);
    va_end(args);
    return result;
}
inline int measureWide(const wchar_t *fmt, va_list args)
{
    auto converted = wideFormat(fmt);
    for (size_t n = 256; n <= (1u << 22); n *= 2)
    {
        std::vector<wchar_t> temp(n);
        va_list copy;
        va_copy(copy, args);
        int written = std::vswprintf(temp.data(), n, converted.c_str(), copy);
        va_end(copy);
        if (written >= 0)
            return written;
    }
    return -1;
}
} // namespace dao::port::text
