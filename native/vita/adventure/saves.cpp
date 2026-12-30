#include "saves.h"
#include "area/ui/bitmap_font.h"
#include <algorithm>
#include <stdexcept>

namespace dao::vita::adventure {
namespace {
using Status=checkpoint::Status;
std::string label(unsigned n)
{
    return n==Play::automatic ? "Autosave" : "Slot "+std::to_string(n);
}
std::string status(const checkpoint::Info &info)
{
    switch (info.status) {
    case Status::empty: return "Empty";
    case Status::corrupt: return "Damaged save";
    case Status::incompatible:
        return info.hasPrevious ? "Earlier save available" : "Different campaign data or version";
    case Status::ready: break;
    }
    const unsigned seconds=info.ticks/30;
    return (info.recovered ? "Recovered  " : info.hasDraft ? "Origin  " : "Imported  ")+
           std::to_string(seconds/60)+"m "+std::to_string(seconds%60)+"s";
}
} // namespace

std::string saveCaption(const checkpoint::SlotTitle &title)
{
    // The panel detail line fits 52 bitmap cells. Fold UTF-8 before
    // shortening, so a long name cannot hide the location or split a glyph.
    auto shortText=[](std::string_view source,std::size_t limit) {
        auto text=ui::bitmap::display(source);
        if (text.size()>limit) text.replace(limit-3,std::string::npos,"...");
        return text;
    };
    auto name=shortText(title.hero,20);
    if (name.empty()) name="Imported";
    if (title.area.empty()) return name;
    // Standard area resources prefix their readable name with a module
    // and numbered area code. Retain unknown naming schemes intact.
    auto area=title.area;
    const auto split=area.find('_');
    if (split!=area.npos && split>=3 && split+1<area.size() &&
        area.compare(split-2,2,"ar")==0 && area.find_first_of("0123456789")<split)
        area.erase(0,split+1);
    std::replace(area.begin(),area.end(),'_',' ');
    return name+"   "+shortText(area,49-name.size());
}

Saves::Saves(const Play &game,Mode operation) : mode(operation)
{
    if (!scan(game) && mode==Mode::startup) {
        choice=Result::start;
        return;
    }
    selected=mode==Mode::save ? 1 : 0;
    list();
}

bool Saves::scan(const Play &game)
{
    bool any=false;
    for (unsigned i=0;i<slots.size();++i) {
        try {
            slots[i]=game.describe(i);
            any|=slots[i]->info.status!=Status::empty;
        } catch (const std::runtime_error &) {
            // A missing file is empty. An I/O failure must never offer an
            // unchecked overwrite or make other local saves inaccessible.
            slots[i].reset();
            any=true;
        }
    }
    return any;
}

void Saves::retry(const Play &game)
{
    scan(game);
    list();
}

void Saves::list()
{
    choice=Result::browsing;
    confirming=backup=false;
    std::vector<ui::Panel::Choice> rows;
    if (mode==Mode::startup)
        rows.push_back({"Start campaign",true,"Begin from the installed starting point"});
    for (unsigned i=mode==Mode::save ? 1 : 0;i<slots.size();++i) {
        if (!slots[i]) {
            rows.push_back({label(i)+"   Storage error",false,"Check the card and reopen the save list"});
            continue;
        }
        const auto &entry=*slots[i];
        const auto &slot=entry.info;
        const auto enabled=mode==Mode::save || slot.status==Status::ready || slot.hasPrevious;
        std::string help=mode==Mode::save ? "Save the current game" : "Choose a save to load";
        if (slot.status==Status::ready) help=saveCaption(entry.current);
        else if (slot.hasPrevious) help=saveCaption(entry.previous);
        else if (!enabled) help="No compatible save here";
        rows.push_back({label(i)+"   "+status(slot),enabled,std::move(help)});
    }
    screen.openList(mode==Mode::save ? "Save game" : "Load game",std::move(rows),row);
}

void Saves::press(ui::Panel::Key key)
{
    if (choice!=Result::browsing) return;
    const auto button=screen.press(key);
    using Action=ui::Panel::Action;
    if (button.action==Action::cancelled) {
        if (confirming) list();
        else choice=Result::back;
        return;
    }
    if (button.action!=Action::selected) return;
    if (confirming) {
        if (!button.index) { list(); return; }
        if (mode==Mode::startup && row==0) choice=Result::start;
        else choice=mode==Mode::save ? Result::save : Result::load;
        backup=button.index==2;
        return;
    }
    row=unsigned(button.index);
    if (mode==Mode::startup && !row) {
        confirming=true;
        screen.openList("Start campaign",{
            {"Back",true,"Return to the save list"},
            {"Start campaign",true,"Later autosaves may replace an earlier autosave"}
        });
        return;
    }
    selected=row+unsigned(mode==Mode::save)-unsigned(mode==Mode::startup);
    const auto &entry=slots.at(selected).value();
    const auto &slot=entry.info;
    if (mode==Mode::save && slot.status==Status::empty) {
        choice=Result::save;
        return;
    }
    confirming=true;
    const bool saving=mode==Mode::save;
    std::vector<ui::Panel::Choice> rows{{"Back",true,
        saving ? "Return to the save list" : "Loading will replace unsaved progress"}};
    if (saving) {
        rows.push_back({"Replace this save",true,"The older backup may be replaced"});
    } else {
        const bool ready=slot.status==Status::ready;
        rows.push_back({"Load this save",ready,ready ? saveCaption(entry.current) : status(slot)});
        if (slot.hasPrevious)
            rows.push_back({"Load previous save",true,saveCaption(entry.previous)});
    }
    screen.openList(label(selected)+"   "+status(slot),std::move(rows));
}
} // namespace dao::vita::adventure
