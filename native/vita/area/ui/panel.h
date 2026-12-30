#pragma once

#include "../renderer.h"
#include <string>
#include <string_view>
#include <vector>

namespace dao::vita::ui {
// A modal view, independent of controller bindings and campaign data.
// Dispatch a key on each button edge. Only navigation keys should repeat.
class Panel {
public:
    struct Choice {
        std::string label;
        bool enabled = true;
        std::string detail;
    };
    enum class Key { up, down, pageUp, pageDown, confirm, cancel };
    enum class Action { none, selected, finished, cancelled };
    struct Result {
        Action action = Action::none;
        std::size_t index = 0; // original caller index when selected
    };

    void openText(std::string_view title, std::string_view body);
    void openList(std::string_view title, std::vector<Choice> choices, std::size_t selected = 0);
    void close();
    bool active() const { return mode != Mode::closed; }
    bool showingText() const { return mode == Mode::text; }
    Result press(Key key);
    // While active, replaces only the native HUD, leaving the world intact.
    void draw(Frame &frame) const;

    std::size_t selected() const { return current; }
    std::size_t firstVisible() const { return first; }
    std::size_t rowCount() const;

private:
    enum class Mode { closed, text, list };
    static constexpr std::size_t textRows = 7, textColumns = 50, listRows = 6;
    void paint();

    Mode mode = Mode::closed;
    std::string heading;
    std::vector<std::string> lines;
    std::vector<Choice> items;
    std::size_t first = 0, current = 0;
    std::vector<Rect> overlay;
};
} // namespace dao::vita::ui
