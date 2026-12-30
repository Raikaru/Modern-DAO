#pragma once

#include "play.h"
#include <optional>

namespace dao::vita::adventure {
std::string saveCaption(const checkpoint::SlotTitle &title);

// The slot browser is outside the simulation. It does not consume a world
// tick, become part of a save, or copy a checkpoint to the linked host.
class Saves {
public:
    enum class Mode { startup, save, load };
    enum class Result { browsing, back, save, load, start };
    explicit Saves(const Play &play,Mode mode);
    const ui::Panel &panel() const { return screen; }
    Result result() const { return choice; }
    unsigned slot() const { return selected; }
    bool previous() const { return backup; }
    void press(ui::Panel::Key key);
    // Re-read the files after failed I/O without changing the selected row.
    void retry(const Play &play);
private:
    std::array<std::optional<checkpoint::SlotSummary>,checkpoint::slotCount> slots;
    Mode mode;
    Result choice=Result::browsing;
    ui::Panel screen;
    bool confirming=false,backup=false;
    unsigned selected{},row{};
    bool scan(const Play &game);
    void list();
};
} // namespace dao::vita::adventure
