#include "creator.h"
#include "session.h"
#include "area/avatar.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;
using Key=Creator::Key;
using Page=Creator::Page;

void check(bool value,const char *what)
{
    if (!value) throw std::runtime_error(what);
}
void choose(Creator &menu,std::size_t row)
{
    check(menu.panel().active() && row<menu.panel().rowCount(),"Missing creation choice");
    while (menu.panel().selected()!=row)
        menu.press(menu.panel().selected()<row ? Key::down : Key::up);
    Frame frame;
    menu.draw(frame);
    check(frame.ui.size()<4096 && !frame.ui.empty(),"Invalid creator screen");
    menu.press(Key::confirm);
}
void exercise(const Files &files,const creation::Rules &rules,int g,int c)
{
    Creator menu(rules,files.text,[&](const auto &key) { return files.hasScene(key); });
    check(menu.page()==Page::entry,"No new game screen");
    choose(menu,0);
    choose(menu,9);
    check(menu.page()==Page::summary,"Accepted unfinished draft");
    choose(menu,0);
    choose(menu,g==creation::female);
    choose(menu,1);
    choose(menu,c==creation::rogue);
    auto &hero=menu.draft();
    check(hero.identity.gender==g && hero.identity.classId==c,"Identity selection");
    choose(menu,2);
    choose(menu,0);
    check(menu.page()==Page::model && files.hasScene(menu.avatar()),"Missing preview");
    const auto original=menu.avatar();
    const auto armed=armedAvatarResource(c,original.substr(3));
    if (files.hasScene(armed))
        check(original==armed,"Wrong class preview");
    Frame frame;
    menu.draw(frame);
    check(frame.ui.size()<4096 && !frame.ui.empty(),"Invalid preview label");
    menu.press(Key::down);
    const auto other=menu.avatar();
    menu.press(Key::cancel);
    menu.press(Key::cancel);
    check(menu.avatar()==original,"Unconfirmed appearance");
    choose(menu,2);
    choose(menu,0);
    menu.press(Key::down);
    menu.press(Key::confirm);
    check(menu.avatar()==other && menu.page()==Page::summary,"Appearance assignment");
    choose(menu,3);
    choose(menu,0);
    const auto name=hero.identity.name;
    choose(menu,4);
    choose(menu,2);
    choose(menu,0);
    check(menu.page()==Page::name,"Empty name accepted");
    menu.press(Key::cancel);
    check(hero.identity.name==name,"Cancelled name retained");
    choose(menu,4);
    choose(menu,2);
    for (char ch : std::string("ARI")) choose(menu,3+ch-'A');
    choose(menu,0);
    check(hero.identity.name=="Ari","Character name input");
    choose(menu,5);
    choose(menu,0);
    choose(menu,0);
    check(hero.spent[0]==1,"No attribute increase");
    choose(menu,1);
    check(!hero.spent[0],"No attribute refund");
    menu.press(Key::cancel);
    menu.press(Key::cancel);
    choose(menu,6);
    check(menu.page()==Page::skills && menu.panel().rowCount()>2,"No skill names");
    choose(menu,1);
    choose(menu,1);
    check(menu.panel().showingText(),"Missing skill description");
    menu.press(Key::cancel);
    menu.press(Key::cancel);
    menu.press(Key::cancel);
    choose(menu,8);
    check(creation::preview(rules,hero).ready(),"Invalid recommended allocation");
    choose(menu,9);
    check(menu.page()==Page::review,"Missing final review");
    menu.press(Key::cancel);
    choose(menu,9);
    choose(menu,0);
    check(menu.accepted(),"Failed to confirm character");
    unsigned next=4;
    const auto result=creation::finish(rules,hero,{0,1,2,3,[&]{return next++;}});
    check(result.actor.id==3 && files.hasScene(result.origin.area) &&
          files.templates->hasArea(result.origin.area) && !result.origin.waypoint.empty(),
          "Incompatible starting area");
    result.inventory.validate();
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==2,"Expected a private new-game campaign folder");
    const auto files=Files::read(argv[1],8u<<20);
    check(files.templates && !files.saved && !files.effects && files.party.party.empty() &&
          files.plots.saves.empty(),"Imported save state in new game");
    const auto rules=creation::load(*files.tables,files.templates->creation());
    const auto present=[&](const auto &id) { return files.hasScene(id); };
    unsigned count=0;
    for (const auto g : {creation::male,creation::female})
        for (const auto c : {creation::warrior,creation::rogue}) {
            const auto &presets=rules.presets[g-1];
            if (std::none_of(presets.begin(),presets.end(),[&](const auto &p) {
                    return present(avatarResource(c,p,present)); })) continue;
            exercise(files,rules,g,c);
            ++count;
        }
    check(count>0,"No available appearance");
    std::printf("Manual orders and review passed for %u identity pairs\n",count);
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
