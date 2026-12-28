#pragma once
#include <cstddef>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>

namespace dao::port::text
{
// Resource files store little-endian UTF-16 even on a 32-bit wchar_t host.
// Read each code unit by value, including in unaligned archive records.
inline std::wstring fromUtf16(const void *data, size_t units)
{
    if (!data)
        return {};
    const auto *p = static_cast<const unsigned char *>(data);
    auto get = [p](size_t i) { return unsigned(p[i * 2]) | (unsigned(p[i * 2 + 1]) << 8); };
    std::wstring s;
    for (size_t i = 0; i < units; i++)
    {
        unsigned u = get(i);
        if (!u)
            break;
        if (u >= 0xd800 && u <= 0xdbff)
        {
            if (++i >= units)
                return {};
            unsigned l = get(i);
            if (l < 0xdc00 || l > 0xdfff)
                return {};
            if (sizeof(wchar_t) == 2)
            {
                s.push_back(wchar_t(u));
                u = l;
            }
            else
                u = 0x10000 + ((u - 0xd800) << 10) + (l - 0xdc00);
        }
        else if (u >= 0xdc00 && u <= 0xdfff)
            return {};
        s.push_back(wchar_t(u));
    }
    return s;
}
inline std::u16string toUtf16(const wchar_t *p, size_t count)
{
    std::u16string s;
    if (!p)
        return s;
    for (size_t i = 0; i < count; i++)
    {
        unsigned c = unsigned(p[i]);
        if (c > 0x10ffff || (sizeof(wchar_t) > 2 && c >= 0xd800 && c <= 0xdfff))
            return {};
        if (c > 0xffff)
        {
            c -= 0x10000;
            s.push_back(char16_t(0xd800 + (c >> 10)));
            c = 0xdc00 + (c & 1023);
        }
        s.push_back(char16_t(c));
    }
    return s;
}

// Pointers are borrowed by the animation and UI layers. Keep their text
// stable even if the memory-mapped archive is unloaded between frames.
inline const wchar_t *archiveString(const void *data, size_t units)
{
    static std::mutex lock;
    static std::unordered_set<std::wstring> pool;
    auto s = fromUtf16(data, units);
    if (s.empty())
        return L"";
    std::lock_guard<std::mutex> hold(lock);
    return pool.insert(std::move(s)).first->c_str();
}
} // namespace dao::port::text
