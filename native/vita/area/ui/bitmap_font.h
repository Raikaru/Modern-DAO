#pragma once

#include "../../font.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace dao::vita::ui::bitmap {
// The built-in 5x7 alphabet is ASCII. Fold common Latin accents and
// punctuation, and reserve a single cell per unsupported code point.
inline unsigned nextCode(std::string_view text, std::size_t &at)
{
    const unsigned lead = static_cast<unsigned char>(text[at++]);
    if (lead < 0x80) return lead;
    if (lead < 0xc2 || lead > 0xf4) return '?';
    const unsigned bytes = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    unsigned code = lead & (0x3fu >> bytes);
    for (unsigned n = 0; n < bytes; ++n) {
        if (at == text.size() || (text[at] & 0xc0) != 0x80) return '?';
        code = (code << 6) | (text[at++] & 0x3f);
    }
    if ((bytes == 2 && code < 0x800) || (bytes == 3 && code < 0x10000)) return '?';
    return code;
}

inline std::string display(std::string_view source, bool multiline = false)
{
    std::string out;
    out.reserve(source.size());
    for (std::size_t i = 0; i < source.size();) {
        const unsigned c = nextCode(source,i);
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i < source.size() && source[i] == '\n') ++i;
            out += multiline ? '\n' : ' ';
        } else if (c >= ' ' && c <= '~') out += char(c);
        else if (c == '\t' || c == 0xa0) out += ' ';
        else if (c == 0x2018 || c == 0x2019) out += '\'';
        else if (c == 0x201c || c == 0x201d || c == 0xab || c == 0xbb) out += '"';
        else if (c >= 0x2010 && c <= 0x2015) out += '-';
        else if (c == 0x2026) out += "...";
        else if (c == 0xdf) out += "SS";
        else if (c == 0xc6 || c == 0xe6) out += "AE";
        else if (c == 0x152 || c == 0x153) out += "OE";
        else if (c >= 0xc0 && c <= 0xff) {
            constexpr char latin[] = "AAAAAAACEEEEIIIIDNOOOOOXOUUUUYPS"
                                     "AAAAAAACEEEEIIIIDNOOOOO/OUUUUYPY";
            static_assert(sizeof(latin) == 65);
            out += latin[c-0xc0];
        } else if (c < 0x300 || c > 0x36f) out += '?';
    }
    return out;
}

// Merge vertical runs in the same 5x7 bitmap alphabet as the HUD. The
// fixed upper bound protects the shared 4096-rectangle GXM stream.
struct Stroke { std::uint8_t x, y, w, h; };
struct Glyph { Stroke strokes[9]{}; unsigned count = 0; };

constexpr Glyph glyph(const unsigned char *bits)
{
    unsigned rows[7]{};
    for (unsigned i = 0; i < 7; ++i) rows[i] = bits[i];
    Glyph out;
    for (unsigned y = 0; y < 7; ++y) {
        for (unsigned x = 0; x < 5; ++x) {
            if (!(rows[y] & (16u >> x))) continue;
            unsigned end = x, mask = 0, bottom = y;
            while (end < 5 && (rows[y] & (16u >> end))) mask |= 16u >> end++;
            while (bottom < 7 && (rows[bottom] & mask) == mask) rows[bottom++] &= ~mask;
            using U = std::uint8_t;
            out.strokes[out.count++] = {U(x),U(y),U(end-x),U(bottom-y)};
        }
    }
    return out;
}

struct Symbol { char key; unsigned char bits[7]; };
constexpr Symbol extra[] = {
    {'!', {4,4,4,4,4,0,4}}, {'"', {10,10,0,0,0,0,0}},
    {'#', {10,10,31,10,31,10,10}}, {'$', {4,15,20,14,5,30,4}},
    {'%', {24,25,2,4,8,19,3}}, {'&', {12,18,18,12,20,18,13}},
    {'\'',{4,4,8,0,0,0,0}}, {'(', {2,4,8,8,8,4,2}},
    {')', {8,4,2,2,2,4,8}}, {'*', {0,4,21,14,21,4,0}},
    {',', {0,0,0,0,6,4,8}}, {';', {0,6,6,0,6,4,8}},
    {'<', {2,4,8,16,8,4,2}}, {'=', {0,0,31,0,31,0,0}},
    {'>', {8,4,2,1,2,4,8}}, {'?', {14,17,1,2,4,0,4}},
    {'@', {14,17,23,21,23,16,14}}, {'[', {14,8,8,8,8,8,14}},
    {'\\',{16,16,8,4,2,1,1}}, {']', {14,2,2,2,2,2,14}},
    {'^', {4,10,17,0,0,0,0}}, {'_', {0,0,0,0,0,0,31}},
    {'{', {3,4,4,8,4,4,3}}, {'|', {4,4,4,4,4,4,4}},
    {'}', {24,4,4,2,4,4,24}}, {'~', {0,0,9,21,18,0,0}}
};

constexpr auto alphabet()
{
    using namespace device::font;
    std::array<Glyph,128> out{};
    for (unsigned i = 0; i < sizeof(symbols)-1; ++i) out[unsigned(symbols[i])] = glyph(glyphs[i]);
    for (const auto &s : extra) out[unsigned(s.key)] = glyph(s.bits);
    for (unsigned i = 0; i < 26; ++i) out['a'+i] = out['A'+i];
    out[96] = out['\''];
    return out;
}
inline constexpr auto font = alphabet();

template<class Canvas>
void text(Canvas &canvas, unsigned x, unsigned y, std::string_view s, std::uint32_t c,
          unsigned columns, unsigned scale = 2)
{
    const auto n = std::min<std::size_t>(s.size(),columns);
    for (unsigned i = 0; i < n; ++i, x += 6*scale) {
        const auto ch = static_cast<unsigned char>(s.size() > n && n-i <= 3 ? '.' : s[i]);
        const auto &g = font[ch < font.size() ? ch : '?'];
        for (unsigned j = 0; j < g.count; ++j) {
            auto r = g.strokes[j];
            canvas.box(x+r.x*scale,y+r.y*scale,r.w*scale,r.h*scale,c);
        }
    }
}
} // namespace dao::vita::ui::bitmap
