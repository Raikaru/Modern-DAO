#include "panel.h"

#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita;
using Panel = ui::Panel;
using Key = Panel::Key;
using Action = Panel::Action;

void check(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

std::vector<Rect> render(const Panel &panel)
{
    Frame frame;
    frame.ui.push_back({1,2,3,4,5});
    frame.batches.resize(1);
    frame.batches[0].mesh = 91;
    frame.contacts.count = 2;
    panel.draw(frame);
    check(frame.batches.size() == 1 && frame.batches[0].mesh == 91 && frame.contacts.count == 2,
          "Panel changed world geometry");
    if (panel.active()) {
        check(frame.ui.size() > 1 && frame.ui.size() <= 4096, "Panel exceeded rectangle budget");
        for (const auto &r : frame.ui)
            check(r.w && r.h && r.x+r.w <= 960 && r.y+r.h <= 544, "Out-of-range panel rectangle");
    } else check(frame.ui.size() == 1 && frame.ui.front().rgba == 5, "Inactive panel replaced HUD");
    return frame.ui;
}

bool same(const std::vector<Rect> &a, const std::vector<Rect> &b)
{
    return a.size() == b.size() && std::equal(a.begin(),a.end(),b.begin(),[](Rect x, Rect y) {
        return x.x==y.x && x.y==y.y && x.w==y.w && x.h==y.h && x.rgba==y.rgba;
    });
}

void lists()
{
    Panel p;
    render(p);
    p.openList("Travel",{},5);
    check(!p.rowCount() && p.press(Key::confirm).action == Action::none, "Selected empty list");
    render(p);
    check(p.press(Key::cancel).action == Action::cancelled && !p.active(), "Cancel failed");
    std::vector<Panel::Choice> rows(18,{"A place",true,"Travel here"});
    rows[1] = {"Gate",false,"Closed"};
    p.openList("Travel",rows,1);
    auto locked = render(p);
    check(p.press(Key::confirm).action == Action::none && same(locked,render(p)), "Selected disabled item");
    p.press(Key::down);
    check(!same(locked,render(p)), "Selection did not redraw");
    p.press(Key::pageDown);
    check(p.selected() == 8 && p.firstVisible() == 3, "List paging failed");
    p.press(Key::pageUp);
    check(p.selected() == 2 && p.firstVisible() == 2, "Page up failed");
    auto next = p.press(Key::confirm);
    check(next.action == Action::selected && next.index == 2 && !p.active(), "Wrong selection");
    check(p.press(Key::confirm).action == Action::none, "Selection repeated");
    p.openList("Travel",rows,900);
    p.press(Key::down);
    check(p.selected() == 17 && p.firstVisible() == 12, "End selection outside list");
    p.close();
    render(p);
}

void text()
{
    Panel p;
    p.openText("Note","\r\nOne\rTwo\n\nThree");
    check(p.rowCount() == 5 && p.press(Key::confirm).action == Action::finished, "Paragraph layout");
    p.openText("Note",std::string(901,'X'));
    check(p.rowCount() == 19, "Long word layout");
    p.press(Key::up);
    check(p.firstVisible() == 0, "Text scrolled above first row");
    p.press(Key::confirm);
    check(p.firstVisible() == 7 && p.active(), "Did not advance text");
    p.press(Key::pageDown);
    check(p.firstVisible() == 12, "Text scrolled beyond bottom");
    auto end = render(p);
    p.press(Key::down);
    check(same(end,render(p)), "Bottom changed on repeat");
    check(p.press(Key::confirm).action == Action::finished && !p.active(), "Final page remained open");
    p.openText("Note","Caf\xc3\xa9 \xe2\x80\x94 \xe2\x80\x98yes\xe2\x80\x99 \xe6\x9c\x88");
    auto utf = render(p);
    p.openText("Note","Cafe - 'yes' ?");
    check(same(utf,render(p)), "UTF-8 fallback changed");
    p.openText("Note",std::string(48,'A')+" short");
    auto wrap = render(p);
    p.openText("Note",std::string(48,'A')+"\nshort");
    check(same(wrap,render(p)), "Wrapped through a word boundary");
}

void limits()
{
    for (int c = 33; c <= 126; ++c) {
        Panel p;
        std::string dense(1001,char(c));
        p.openText(dense,dense);
        render(p);
        p.openList(dense,std::vector<Panel::Choice>(13,{dense,false,dense}),12);
        render(p);
    }
}
} // namespace

int main()
{
    try {
        lists();
        text();
        limits();
        std::puts("Vita panel tests passed");
    } catch (const std::exception &e) {
        std::fprintf(stderr,"Vita panel error. %s\n",e.what());
        return 1;
    }
}
