#pragma once

#include "area/ui/panel.h"
#include "campaign/talk.h"
#include "creation/creation.h"

#include <functional>
#include <optional>

namespace dao::vita::adventure {
// One controller path for the interactive program and recorded input.
// The draft stays mutable until the caller commits the final result.
class Creator {
public:
    using Key = ui::Panel::Key;
    using Available = std::function<bool(const std::string &)>;
    enum class Page { entry, summary, gender, profession, appearance, model, voice, name,
                      attributes, attribute, skills, talents, ability, review, message, complete, exit };
    Creator(const creation::Rules &,const campaign::TalkTables &,Available hasScene);
    void press(Key key);
    void draw(Frame &frame) const;
    Page page() const { return on; }
    bool accepted() const { return on==Page::complete; }
    bool cancelled() const { return on==Page::exit; }
    const creation::Draft &draft() const { return hero; }
    const ui::Panel &panel() const { return menu; }
    std::string avatar() const;
    void error(const std::string &explanation);
private:
    using Choice=ui::Panel::Choice;
    const creation::Rules &rules;
    const campaign::TalkTables &text;
    Available hasScene;
    creation::Draft hero;
    creation::Preview status;
    ui::Panel menu;
    std::vector<std::string> presets;
    std::vector<int> options;
    Page on=Page::entry, previous=Page::summary;
    std::size_t focus{}, editIndex{};
    std::string editing, custom;
    bool skill{};
    bool supported(int gender,int classId) const;
    std::string local(unsigned id,const std::string &fallback) const;
    void start(int gender,int classId);
    void show(Page page,std::size_t row=0);
    void select(std::size_t row);
    void back();
    void summary();
    void chooseAbility(std::size_t row);
    void nameKey(std::size_t row);
};
} // namespace dao::vita::adventure
