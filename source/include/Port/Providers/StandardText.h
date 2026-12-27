#pragma once
#include <algorithm>
#include <codecvt>
#include <cstddef>
#include <locale>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace dao { namespace port { namespace text {
// The standalone tests exercise both UTF-16 (Windows) and scalar-value
// wchar_t hosts. Do not use the current process locale for UTF-8 resources.
using Codec = typename std::conditional<sizeof(wchar_t) == 2,
                                       std::codecvt_utf8_utf16<wchar_t>, std::codecvt_utf8<wchar_t>>::type;
inline std::wstring fromUtf8(const char *bytes, std::size_t size)
{
    if (!bytes || !size)
        return {};
    try
    {
        std::wstring_convert<Codec> converter;
        auto result = converter.from_bytes(bytes, bytes + size);
        return converter.converted() == size ? result : std::wstring{};
    }
    catch (const std::range_error &)
    {
        return {};
    }
}
inline std::string toUtf8(const wchar_t *text, std::size_t size)
{
    if (!text || !size)
        return {};
    try
    {
        std::wstring_convert<Codec> converter;
        auto result = converter.to_bytes(text, text + size);
        return converter.converted() == size ? result : std::string{};
    }
    catch (const std::range_error &)
    {
        return {};
    }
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
