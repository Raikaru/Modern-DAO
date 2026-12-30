#include "creator.h"
#include "area/avatar.h"
#include "area/hud.h"

#include <algorithm>
#include <stdexcept>

namespace dao::vita::adventure {
namespace {
using namespace creation;
using std::to_string;
constexpr const char *attributes[]={"Strength","Dexterity","Willpower","Magic","Cunning","Constitution"};
constexpr std::string_view alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZ -'";
enum Row : std::size_t { gender, profession, appearance, voice, name, stats, skills, talents, autoAssign, accept };
std::string role(int value) { return value==warrior ? "Warrior" : "Rogue"; }
std::string genderLabel(int value) { return value==female ? "Female" : "Male"; }
std::string remaining(int n) { return n==0 ? "Done" : to_string(n)+" remaining"; }
} // namespace

Creator::Creator(const Rules &data,const campaign::TalkTables &dictionary,Available available)
    : rules(data),text(dictionary),hasScene(std::move(available))
{
    if (!hasScene) throw std::invalid_argument("Missing character scenes");
    for (const int c : {warrior,rogue}) for (const int g : {male,female}) {
        if (!supported(g,c)) continue;
        start(g,c);
        show(Page::entry);
        return;
    }
    throw std::runtime_error("NO PLAYABLE APPEARANCES");
}

std::string Creator::local(unsigned id,const std::string &fallback) const
{
    if (id && id!=~0u)
        if (const auto s=text.find(id); s && !s->empty()) return *s;
    return fallback;
}

bool Creator::supported(int g,int c) const
{
    if (std::none_of(rules.origins.begin(),rules.origins.end(),[=](const auto &r) {
        return r.classId==c;
    })) return false;
    for (const auto &preset : rules.presets.at(g-1))
        if (hasScene(avatarResource(c,preset,hasScene))) return true;
    return false;
}

void Creator::start(int g,int c)
{
    auto next=defaults(rules,g,c);
    presets.clear();
    for (const auto &s : rules.presets.at(g-1))
        if (hasScene(avatarResource(c,s,hasScene))) presets.push_back(s);
    if (presets.empty()) throw std::runtime_error("NO MATCHING APPEARANCE");
    const auto old=hero.identity;
    if (old.gender==g && !old.preset.empty()) {
        next.identity.soundset=old.soundset;
        if (std::find(presets.begin(),presets.end(),old.preset)!=presets.end()) next.identity.preset=old.preset;
    }
    if (std::find(presets.begin(),presets.end(),next.identity.preset)==presets.end())
        next.identity.preset=presets.front();
    if (!custom.empty()) next.identity.name=custom;
    if (old.classId==c) {
        next.spent=hero.spent;
        next.skills=hero.skills;
        next.talents=hero.talents;
    }
    hero=std::move(next);
}

std::string Creator::avatar() const
{
    const auto &preset=on==Page::model ? presets.at(editIndex) : hero.identity.preset;
    return avatarResource(hero.identity.classId,preset,hasScene);
}

void Creator::summary()
{
    const auto &id=hero.identity;
    std::string sound;
    for (const auto &v : rules.voices) if (v.id==id.soundset && v.gender==id.gender)
        sound=local(v.nameId,"Voice "+to_string(v.id));
    const auto current=std::find(presets.begin(),presets.end(),id.preset)-presets.begin();
    std::vector<Choice> choices{
        {"Gender     "+genderLabel(id.gender),true,"Dalish elf"},
        {"Class      "+role(id.classId),true,"Changing class resets purchased abilities and stats"},
        {"Appearance "+to_string(current+1)+" of "+to_string(presets.size()),true,"Preview a face and the starting equipment"},
        {"Voice      "+sound,!sound.empty(),"Choose the character's voice set"},
        {"Name       "+id.name,true,"Choose a first name"},
        {"Attributes   "+remaining(status.attributePoints),true,"Spend attribute points"},
        {"Skills       "+remaining(status.skillPoints),true,"Choose starting skills"},
        {"Talents      "+remaining(status.talentPoints),true,"Choose starting talents"},
        {"Assign remaining points",!status.ready(),"Use the class recommendations"},
        {"Review character",status.ready(),status.ready() ? "Confirm your choices and start playing" :
            (status.errors.empty() ? "Spend all remaining points first" : status.errors.front())}
    };
    menu.openList("Dalish elf",std::move(choices),focus);
}

void Creator::show(Page page,std::size_t row)
{
    on=page;
    const auto &id=hero.identity;
    status=preview(rules,hero);
    std::vector<Choice> choices;
    using P=Page;
    switch (page) {
    case P::entry:
        menu.openList("Dragon Age  Origins",{{"New game",true,"Dalish Elf     Warrior or Rogue"},
                      {"Back",true,"Return to the title screen"}},row);
        return;
    case P::summary: summary(); return;
    case P::gender:
        for (auto g : {male,female}) choices.push_back({genderLabel(g),supported(g,id.classId),{}});
        menu.openList("Gender",std::move(choices),id.gender==female);
        return;
    case P::profession:
        for (auto c : {warrior,rogue})
            choices.push_back({role(c),supported(id.gender,c),c==id.classId ? "Current class" :
                "Resets attribute, skill and talent purchases"});
        menu.openList("Class",std::move(choices),id.classId==rogue);
        return;
    case P::appearance:
        for (std::size_t i=0;i<presets.size();++i)
            choices.push_back({"Appearance "+to_string(i+1),true,presets[i]==id.preset ? "Current appearance" : "Preview"});
        menu.openList("Appearance",std::move(choices),row);
        return;
    case P::voice:
        options.clear();
        for (const auto &v : rules.voices) if (v.gender==id.gender) {
            if (v.id==id.soundset) row=choices.size();
            options.push_back(v.id);
            choices.push_back({local(v.nameId,"Voice "+to_string(choices.size()+1)),true,
                               v.id==id.soundset ? "Current voice" : "Select voice"});
        }
        menu.openList("Voice",std::move(choices),row);
        return;
    case P::name:
        choices={{"Use this name",!editing.empty() && editing.back()!=' ',editing},
                 {"Backspace",!editing.empty(),editing},{"Clear",!editing.empty(),editing}};
        for (char ch : alphabet) {
            const bool space=ch==' ';
            const bool legal=editing.size()<32 && !(space && (editing.empty() || editing.back()==' '));
            choices.push_back({space ? std::string("Space") : std::string(1,ch),legal,editing});
        }
        menu.openList(editing.empty() ? "First name" : editing,std::move(choices),row);
        return;
    case P::attributes:
        for (unsigned i=0;i<attributeCount;++i)
            choices.push_back({attributes[i]+std::string("   ")+to_string(status.attributes[i]),true,
                               to_string(hero.spent[i])+" points assigned"});
        choices.push_back({"Done",true,{}});
        menu.openList("Attributes   "+to_string(status.attributePoints)+" left",std::move(choices),row);
        return;
    case P::attribute:
        menu.openList(attributes[editIndex]+std::string("   ")+to_string(status.attributes[editIndex]),
            {{"Increase",status.attributePoints>0,remaining(status.attributePoints)},
             {"Decrease",hero.spent[editIndex]>0,"Return a point to the pool"},
             {"Back",true,{}}},row);
        return;
    case P::skills:
    case P::talents: {
        skill=page==P::skills;
        const auto &list=skill ? status.skills : status.talents;
        const auto &selected=skill ? hero.skills : hero.talents;
        choices.push_back({"Undo last purchase",!selected.empty(),"Return the most recent point"});
        for (const auto &a : list) {
            const std::string state=a.granted ? "Granted" : a.selected ? "Chosen" :
                                    a.available ? "Available" : "Locked";
            choices.push_back({local(a.nameId,a.label),true,state+"    View details"});
        }
        choices.push_back({"Done",true,{}});
        const auto left=skill ? status.skillPoints : status.talentPoints;
        menu.openList(std::string(skill ? "Skills   " : "Talents   ")+to_string(left)+" left",std::move(choices),row);
        return;
    }
    case P::ability: {
        const auto &a=(skill ? status.skills : status.talents).at(editIndex);
        const auto title=local(a.nameId,a.label);
        menu.openList(title,{{"Learn "+title,a.available && !a.granted && !a.selected,
                       a.available ? "Spend one point" : "Already known or requirements unmet"},
                      {"Description",true,"Read the ability description"},{"Back",true,{}}},row);
        return;
    }
    case P::review: {
        std::string line=genderLabel(id.gender)+" Dalish elf   "+role(id.classId);
        choices.push_back({"Begin as "+id.name,status.ready(),line});
        choices.push_back({"Edit character",true,{}});
        for (unsigned i=0;i<attributeCount;++i)
            choices.push_back({std::string(attributes[i])+"   "+to_string(status.attributes[i]),false,{}});
        for (const auto *list : {&status.skills,&status.talents})
            for (const auto &a : *list) if (a.granted || a.selected)
                choices.push_back({local(a.nameId,a.label),false,a.granted ? "Granted" : "Chosen"});
        menu.openList("Review character",std::move(choices),row);
        return;
    }
    default: menu.close(); return;
    }
}

void Creator::nameKey(std::size_t row)
{
    if (!row) {
        hero.identity.name=custom=editing;
        show(Page::summary);
        return;
    }
    if (row==1) {
        if (!editing.empty()) editing.pop_back();
    } else if (row==2) editing.clear();
    else {
        char ch=alphabet.at(row-3);
        if (!editing.empty() && editing.back()!=' ' && editing.back()!='-' &&
            ch>='A' && ch<='Z') ch=char(ch+('a'-'A'));
        editing+=ch;
    }
    show(Page::name,row);
}

void Creator::chooseAbility(std::size_t row)
{
    const auto &a=(skill ? status.skills : status.talents).at(editIndex);
    if (row==1) {
        previous=Page::ability;
        on=Page::message;
        menu.openText(local(a.nameId,a.label),local(a.descriptionId,a.label));
        return;
    }
    if (!row && a.available && !a.granted && !a.selected)
        (skill ? hero.skills : hero.talents).push_back(a.id);
    show(skill ? Page::skills : Page::talents,editIndex+1);
}

void Creator::select(std::size_t row)
{
    using P=Page;
    const auto &id=hero.identity;
    switch (on) {
    case P::entry: show(row ? P::exit : P::summary); break;
    case P::summary:
        focus=row;
        switch (row) {
        case gender: show(P::gender); break;
        case profession: show(P::profession); break;
        case appearance:
            show(P::appearance,std::find(presets.begin(),presets.end(),id.preset)-presets.begin());
            break;
        case voice: show(P::voice); break;
        case name: editing=id.name; show(P::name); break;
        case stats: show(P::attributes); break;
        case skills: show(P::skills); break;
        case talents: show(P::talents); break;
        case autoAssign:
            hero=autofill(rules,hero);
            focus=accept;
            show(P::summary);
            break;
        case accept: if (status.ready()) show(P::review); break;
        }
        break;
    case P::gender: start(row ? female : male,id.classId); show(P::summary); break;
    case P::profession: start(id.gender,row ? rogue : warrior); show(P::summary); break;
    case P::voice: hero.identity.soundset=options.at(row); show(P::summary); break;
    case P::appearance: editIndex=row; show(P::model); break;
    case P::name: nameKey(row); break;
    case P::attributes:
        if (row==attributeCount) show(P::summary);
        else { editIndex=row; show(P::attribute); }
        break;
    case P::attribute:
        if (row==2) show(P::attributes,editIndex);
        else {
            hero.spent.at(editIndex)+=row ? -1 : 1;
            show(P::attribute,row);
        }
        break;
    case P::skills:
    case P::talents: {
        auto &selected=skill ? hero.skills : hero.talents;
        if (!row) {
            if (!selected.empty()) hero=undo(rules,hero,selected.back());
            show(on);
        } else if (row>(skill ? status.skills : status.talents).size()) show(P::summary);
        else { editIndex=row-1; show(P::ability); }
        break;
    }
    case P::ability: chooseAbility(row); break;
    case P::review: show(!row && status.ready() ? P::complete : P::summary); break;
    default: break;
    }
}

void Creator::back()
{
    using P=Page;
    switch (on) {
    case P::entry: show(P::exit); break;
    case P::summary: show(P::entry); break;
    case P::attribute: show(P::attributes,editIndex); break;
    case P::ability: show(skill ? P::skills : P::talents,editIndex+1); break;
    case P::message: show(previous); break;
    case P::model: show(P::appearance,editIndex); break;
    default: show(P::summary); break;
    }
}

void Creator::error(const std::string &explanation)
{
    previous=Page::summary;
    on=Page::message;
    menu.openText("Character creation",explanation);
}

void Creator::press(Key key)
{
    try {
        if (on==Page::model) {
            if (key==Key::confirm) {
                hero.identity.preset=presets.at(editIndex);
                show(Page::summary);
            } else if (key==Key::cancel) back();
            else {
                const bool next=key==Key::down || key==Key::pageDown;
                editIndex=(editIndex+(next ? 1 : presets.size()-1))%presets.size();
            }
            return;
        }
        const auto result=menu.press(key);
        if (result.action==ui::Panel::Action::selected) select(result.index);
        else if (result.action==ui::Panel::Action::cancelled || result.action==ui::Panel::Action::finished) back();
    } catch (const std::runtime_error &e) {
        error(e.what());
    }
}

void Creator::draw(Frame &frame) const
{
    if (on==Page::model)
        drawCharacterPreview(frame,unsigned(editIndex+1),unsigned(presets.size()));
    else menu.draw(frame);
}
} // namespace dao::vita::adventure
