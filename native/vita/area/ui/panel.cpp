#include "panel.h"

#include <algorithm>
#include <utility>

namespace dao::vita::ui {
namespace {
// The built-in 5x7 alphabet is ASCII. Fold common Latin accents and
// punctuation, and reserve a single cell per unsupported code point.
unsigned nextCode(std::string_view text, std::size_t &at)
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

std::string display(std::string_view source, bool multiline = false)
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

std::size_t move(std::size_t row, std::size_t last, std::size_t page, Panel::Key key)
{
    switch (key) {
    case Panel::Key::up: return row ? row-1 : 0;
    case Panel::Key::down: return row < last ? row+1 : last;
    case Panel::Key::pageUp: return row-std::min(page,row);
    case Panel::Key::pageDown: return row+std::min(page,last-row);
    default: return row;
    }
}
} // namespace

void Panel::openText(std::string_view title, std::string_view body)
{
    close();
    heading = display(title);
    const auto text = display(body,true);
    std::string_view remaining(text);
    for (;;) {
        const auto end = remaining.find('\n');
        auto paragraph = remaining.substr(0,end);
        const auto initial = lines.size();
        while (!paragraph.empty()) {
            const auto begin = paragraph.find_first_not_of(' ');
            if (begin == std::string_view::npos) break;
            paragraph.remove_prefix(begin);
            auto n = paragraph.size();
            if (n > textColumns) {
                n = paragraph.rfind(' ',textColumns);
                if (n == std::string_view::npos) n = textColumns;
            }
            lines.emplace_back(paragraph.substr(0,n));
            paragraph.remove_prefix(n);
        }
        if (initial == lines.size()) lines.emplace_back();
        if (end == std::string_view::npos) break;
        remaining.remove_prefix(end+1);
    }
    mode = Mode::text;
    paint();
}

void Panel::openList(std::string_view title, std::vector<Choice> choices, std::size_t selected)
{
    close();
    heading = display(title);
    items = std::move(choices);
    for (auto &item : items) {
        item.label = display(item.label);
        item.detail = display(item.detail);
    }
    current = items.empty() ? 0 : std::min(selected,items.size()-1);
    if (current >= listRows) first = current+1-listRows;
    mode = Mode::list;
    paint();
}

void Panel::close()
{
    mode = Mode::closed;
    first = current = 0;
    heading.clear();
    lines.clear();
    items.clear();
    overlay.clear();
}

std::size_t Panel::rowCount() const
{
    return mode == Mode::list ? items.size() : lines.size();
}

Panel::Result Panel::press(Key key)
{
    if (!active()) return {};
    if (key == Key::cancel) {
        close();
        return {Action::cancelled};
    }
    const auto was = mode == Mode::text ? first : current;
    if (mode == Mode::text) {
        const auto last = lines.size()-std::min(lines.size(),textRows);
        if (key == Key::confirm) {
            if (first == last) {
                close();
                return {Action::finished};
            }
            key = Key::pageDown;
        }
        first = move(first,last,textRows,key);
        if (first != was) paint();
    } else if (!items.empty()) {
        if (key == Key::confirm) {
            if (!items[current].enabled) return {};
            const auto index = current;
            close();
            return {Action::selected,index};
        }
        current = move(current,items.size()-1,listRows,key);
        if (current < first) first = current;
        if (current >= first+listRows) first = current+1-listRows;
        if (current != was) paint();
    }
    return {};
}

void Panel::draw(Frame &frame) const
{
    if (active()) frame.ui.assign(overlay.begin(),overlay.end());
}
} // namespace dao::vita::ui
