#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace dao::vita::campaign::detail {
// Both the direct and Huffman encodings contain UTF-16 code units.
struct Text {
    using Word = std::uint32_t;
    std::string result;
    Word high{};
    void append(Word cp)
    {
        if (cp <= 0x7f) result += char(cp);
        else {
            if (cp <= 0x7ff) result += char(0xc0 | (cp >> 6));
            else {
                if (cp <= 0xffff) result += char(0xe0 | (cp >> 12));
                else {
                    result += char(0xf0 | (cp >> 18));
                    result += char(0x80 | ((cp >> 12) & 63));
                }
                result += char(0x80 | ((cp >> 6) & 63));
            }
            result += char(0x80 | (cp & 63));
        }
    }
    void push(Word unit)
    {
        if (high) {
            const Word start = std::exchange(high, 0);
            if (unit >= 0xdc00 && unit <= 0xdfff) {
                append(0x10000 + ((start-0xd800) << 10) + unit-0xdc00);
                return;
            }
            append(0xfffd);
        }
        if (unit >= 0xd800 && unit <= 0xdbff) high = unit;
        else append(unit >= 0xdc00 && unit <= 0xdfff ? 0xfffd : unit);
    }
    std::string take()
    {
        if (high) append(0xfffd);
        return std::move(result);
    }
};

// The desktop VM indexes UTF-16 units. Preserve those indices even on
// systems with 32-bit wchar_t, including a pair for supplementary glyphs.
template<class String> void appendUtf8(String &out, std::string_view text)
{
    auto invalid = [] { throw std::runtime_error("Invalid campaign UTF-8"); };
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i++]);
        if (lead < 0x80) { out.push_back(wchar_t(lead)); continue; }
        if (lead < 0xc2 || lead > 0xf4) invalid();
        const unsigned following = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
        unsigned cp = lead & (0x3fu >> following);
        for (unsigned n = 0; n < following; ++n) {
            if (i == text.size()) invalid();
            const auto part = static_cast<unsigned char>(text[i++]);
            if ((part & 0xc0) != 0x80) invalid();
            cp = (cp << 6) | (part & 0x3f);
        }
        if ((following == 2 && cp < 0x800) || (following == 3 && cp < 0x10000) ||
            (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) invalid();
        if (cp < 0x10000) out.push_back(wchar_t(cp));
        else {
            cp -= 0x10000;
            out.push_back(wchar_t(0xd800u + (cp >> 10)));
            out.push_back(wchar_t(0xdc00u + (cp & 0x3ff)));
        }
    }
}
} // namespace dao::vita::campaign::detail
