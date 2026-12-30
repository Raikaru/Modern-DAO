#include "saves.h"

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
    case Status::incompatible: return "Different campaign data or version";
    case Status::ready: break;
    }
    const unsigned seconds=info.ticks/30;
    return (info.recovered ? "Recovered  " : info.hasDraft ? "Origin  " : "Imported  ")+
           std::to_string(seconds/60)+"m "+std::to_string(seconds%60)+"s";
}
} // namespace

Saves::Saves(const Play &game,Mode operation) : mode(operation)
{
    bool any=false;
    for (unsigned i=0;i<slots.size();++i) {
        slots[i]=game.inspect(i);
        any|=slots[i].status!=Status::empty;
    }
    if (mode==Mode::startup && !any) {
        choice=Result::back;
        return;
    }
    selected=mode==Mode::save ? 1 : 0;
    list();
}

void Saves::list()
{
    const bool returning=confirming;
    confirming=backup=false;
    std::vector<ui::Panel::Choice> rows;
    if (mode==Mode::startup)
        rows.push_back({"Start campaign",true,"Begin from the installed starting point"});
    for (unsigned i=mode==Mode::save ? 1 : 0;i<slots.size();++i) {
        const auto &slot=slots[i];
        const auto enabled=mode==Mode::save || slot.status==Status::ready || slot.hasPrevious;
        std::string help=mode==Mode::save ? "Save the current game" : "Choose a save to load";
        if (!enabled) help="No compatible save here";
        rows.push_back({label(i)+"   "+status(slot),enabled,std::move(help)});
    }
    auto row=mode==Mode::save ? selected-1 : selected;
    if (mode==Mode::startup) row=returning ? selected+1 : 0;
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
        choice=mode==Mode::save ? Result::save : Result::load;
        backup=button.index==2;
        return;
    }
    if (mode==Mode::startup && !button.index) { choice=Result::back; return; }
    selected=unsigned(button.index)+unsigned(mode==Mode::save)-unsigned(mode==Mode::startup);
    const auto &slot=slots.at(selected);
    if (mode==Mode::save && slot.status==Status::empty) {
        choice=Result::save;
        return;
    }
    confirming=true;
    std::vector<ui::Panel::Choice> rows{{"Back",true,"Keep playing"}};
    if (mode==Mode::save) {
        rows.push_back({"Replace this save",true,"The older backup may be replaced"});
    } else {
        rows.push_back({"Load this save",slot.status==Status::ready,"Unsaved changes will be lost"});
        if (slot.hasPrevious)
            rows.push_back({"Load previous save",true,"Return to the earlier save in this slot"});
    }
    screen.openList(label(selected)+"   "+status(slot),std::move(rows));
}
} // namespace dao::vita::adventure
