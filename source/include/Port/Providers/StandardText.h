#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

namespace dao { namespace port { namespace text {
// Files and settings need a lossless conversion, independent of the C locale.
// Reject the whole string on malformed data so a write cannot silently change
// the spelling of a path or the contents of a user's profile.
static_assert(sizeof(wchar_t) == 2 || sizeof(wchar_t) == 4, "UTF-16 or UTF-32 required");
inline std::wstring fromUtf8(const char *bytes, std::size_t size)
{
    if (!bytes || !size)
        return {};
    std::wstring result;
    result.reserve(size);
    for (std::size_t i = 0; i < size;)
    {
        const auto lead = static_cast<unsigned char>(bytes[i++]);
        if (lead < 0x80)
        {
            result.push_back(lead);
            continue;
        }
        if (lead < 0xc2 || lead > 0xf4)
            return {};
        const unsigned tails = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        if (size - i < tails)
            return {};
        std::uint32_t scalar = lead & (0x3fu >> tails);
        for (unsigned n = 0; n < tails; ++n)
        {
            const auto next = static_cast<unsigned char>(bytes[i++]);
            if ((next & 0xc0) != 0x80)
                return {};
            scalar = (scalar << 6) | (next & 0x3f);
        }
        if ((tails == 2 && scalar < 0x800) || (tails == 3 && scalar < 0x10000) ||
            (scalar >= 0xd800 && scalar <= 0xdfff) || scalar > 0x10ffff)
            return {};
        if (sizeof(wchar_t) == 2 && scalar >= 0x10000)
        {
            scalar -= 0x10000;
            result.push_back(static_cast<wchar_t>(0xd800 + (scalar >> 10)));
            scalar = 0xdc00 + (scalar & 0x3ff);
        }
        result.push_back(static_cast<wchar_t>(scalar));
    }
    return result;
}
inline std::string toUtf8(const wchar_t *text, std::size_t size)
{
    if (!text || !size)
        return {};
    std::string result;
    result.reserve(size);
    for (std::size_t i = 0; i < size; ++i)
    {
        auto scalar = static_cast<std::uint32_t>(text[i]);
        if (sizeof(wchar_t) == 2 && scalar >= 0xd800 && scalar <= 0xdbff)
        {
            if (++i == size)
                return {};
            const auto low = static_cast<std::uint32_t>(text[i]);
            if (low < 0xdc00 || low > 0xdfff)
                return {};
            scalar = 0x10000 + ((scalar - 0xd800) << 10) + (low - 0xdc00);
        }
        if ((scalar >= 0xd800 && scalar <= 0xdfff) || scalar > 0x10ffff)
            return {};
        if (scalar < 0x80)
        {
            result.push_back(static_cast<char>(scalar));
            continue;
        }
        const unsigned tails = scalar < 0x800 ? 1 : scalar < 0x10000 ? 2 : 3;
        const unsigned prefix = tails == 1 ? 0xc0 : tails == 2 ? 0xe0 : 0xf0;
        result.push_back(static_cast<char>(prefix | (scalar >> (6 * tails))));
        for (unsigned n = tails; n > 0; --n)
            result.push_back(static_cast<char>(0x80 | ((scalar >> (6 * (n - 1))) & 0x3f)));
    }
    return result;
}
// Script protocol tags are fixed-width ASCII fields, without a terminator.
inline bool writeTag(const wchar_t *input, char *output, std::size_t width)
{
    if (!input || !output || !width)
        return false;
    for (std::size_t i = 0; i < width; ++i)
        if (static_cast<unsigned>(input[i]) > 127)
            return false;
    for (std::size_t i = 0; i < width; ++i)
        output[i] = static_cast<char>(input[i]);
    return true;
}
// Format the game's plain decimal strings without using the C locale or
// converting through double. Group and decimal marks come from game data.
inline bool formatNumber(unsigned long, const wchar_t *value, int places, wchar_t thousands,
                         wchar_t decimal, wchar_t *output, int capacity)
{
    if (!value || !output || capacity < 1 || places < 0 || places >= capacity)
        return false;
    const bool negative = *value == L'-';
    if (negative)
        ++value;
    std::wstring integer, fraction;
    bool point = false;
    for (; *value; ++value)
    {
        if (*value == L'.' && !point)
            point = true;
        else if (*value >= L'0' && *value <= L'9')
            (point ? fraction : integer).push_back(*value);
        else
            return false;
    }
    if (integer.empty() && fraction.empty())
        return false;
    integer.erase(0, integer.find_first_not_of(L'0'));
    if (integer.empty())
        integer = L"0";
    const auto precision = static_cast<std::size_t>(places);
    const bool round = fraction.size() > precision && fraction[precision] >= L'5';
    fraction.resize(precision, L'0');
    std::wstring digits = integer + fraction;
    if (round)
    {
        auto index = digits.size();
        while (index > 0 && digits[index - 1] == L'9')
            digits[--index] = L'0';
        if (index)
            ++digits[index - 1];
        else
            digits.insert(digits.begin(), L'1');
    }
    const auto whole = digits.size() - precision;
    std::wstring result;
    if (negative)
        result += L'-';
    for (std::size_t i = 0; i < whole; ++i)
    {
        if (thousands && i && (whole - i) % 3 == 0)
            result += thousands;
        result += digits[i];
    }
    if (places)
    {
        if (decimal)
            result += decimal;
        result += digits.substr(whole);
    }
    if (result.size() >= static_cast<std::size_t>(capacity))
        return false;
    std::copy(result.begin(), result.end(), output);
    output[result.size()] = 0;
    return true;
}
}}} // namespace dao::port::text
