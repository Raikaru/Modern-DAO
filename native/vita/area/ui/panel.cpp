#include "panel.h"
#include "bitmap_font.h"

#include <algorithm>
#include <utility>

namespace dao::vita::ui {
namespace {
using bitmap::display;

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
