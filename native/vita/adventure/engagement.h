#pragma once

#include "session.h"

#include <cstdint>
#include <stdexcept>

namespace dao::vita::adventure::engagement {
// A private QA fixture contains only signed stick axes. Area data, names,
// equipment, object IDs and save contents never enter the application.
struct Stick {
    std::int16_t right, forward;
    Input input() const {
        Input result;
        result.right=right/1000.f;
        result.forward=forward/1000.f;
        return result;
    }
};

inline void requireActive(const Session &game)
{
    if (game.busy() || game.paused() || game.stats().triggerErrors || game.stats().eventErrors)
        throw std::runtime_error("INCOMPLETE ENCOUNTER");
}

// Both tests navigate the same menu. The fixture stores the selected row,
// never an address, an actor identifier or a scripted combat outcome.
inline void select(Session &game,unsigned row)
{
    using Key=ui::Panel::Key;
    requireActive(game);
    const auto targets=game.opponents();
    if (row>=targets.size() || !targets[row].visible)
        throw std::runtime_error("ENCOUNTER TARGET UNAVAILABLE");
    const auto before=game.stats().attackOrders;
    game.pause();
    for (unsigned i=0;i<5;++i) game.press(Key::down);
    game.press(Key::confirm);
    const auto &panel=game.activePanel();
    if (panel.showingText() || panel.rowCount()!=targets.size())
        throw std::runtime_error("ENCOUNTER ORDER MENU");
    for (unsigned i=0;i<row;++i) game.press(Key::down);
    if (panel.selected()!=row) throw std::runtime_error("ENCOUNTER CHOICE");
    game.press(Key::confirm);
    requireActive(game);
    if (game.stats().attackOrders!=before+1) throw std::runtime_error("ENCOUNTER ORDER FAILED");
}
} // namespace dao::vita::adventure::engagement
