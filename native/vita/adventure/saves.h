#pragma once

#include "play.h"

namespace dao::vita::adventure {
// The slot browser is outside the simulation. It does not consume a world
// tick, become part of a save, or copy a checkpoint to the linked host.
class Saves {
public:
    enum class Mode { startup, save, load };
    enum class Result { browsing, back, save, load };
    explicit Saves(const Play &play,Mode mode);
    const ui::Panel &panel() const { return screen; }
    Result result() const { return choice; }
    unsigned slot() const { return selected; }
    bool previous() const { return backup; }
    void press(ui::Panel::Key key);
private:
    std::array<checkpoint::Info,checkpoint::slotCount> slots;
    Mode mode;
    Result choice=Result::browsing;
    ui::Panel screen;
    bool confirming=false,backup=false;
    unsigned selected{};
    void list();
};
} // namespace dao::vita::adventure
