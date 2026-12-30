#pragma once

#include "area/ui/panel.h"
#include <optional>

namespace dao::vita::adventure {
// Button bits are supplied by the platform. Menu navigation always takes
// precedence over world actions on the frame a panel closes.
struct CampaignButtons {
    unsigned circle,cross,up,down,leftTrigger,rightTrigger,start,select,link;

    enum class Action { none,pause,explorer,linked };
    Action action(unsigned pressed) const
    {
        if (pressed&start) return Action::pause;
        if (pressed&link) return Action::linked;
        if (pressed&select) return Action::explorer;
        return Action::none;
    }
    std::optional<ui::Panel::Key> key(unsigned pressed) const
    {
        using Key=ui::Panel::Key;
        if (pressed&circle) return Key::cancel;
        if (pressed&cross) return Key::confirm;
        if (pressed&up) return Key::up;
        if (pressed&down) return Key::down;
        if (pressed&leftTrigger) return Key::pageUp;
        if (pressed&rightTrigger) return Key::pageDown;
        return {};
    }
};

class LeaveCampaign {
public:
    explicit LeaveCampaign(CampaignButtons::Action action)
    {
        const bool link=action==CampaignButtons::Action::linked;
        screen.openList(link ? "Enter linked mode?" : "Enter explorer?",{
            {"Keep playing",true,"Use Start to save before leaving"},
            {"Leave campaign",true,"Unsaved progress will be lost"}
        });
    }
    const ui::Panel &panel() const { return screen; }
    std::optional<bool> press(ui::Panel::Key key)
    {
        const auto result=screen.press(key);
        if (result.action==ui::Panel::Action::cancelled) return false;
        if (result.action==ui::Panel::Action::selected) return result.index==1;
        return {};
    }
private:
    ui::Panel screen;
};
} // namespace dao::vita::adventure
