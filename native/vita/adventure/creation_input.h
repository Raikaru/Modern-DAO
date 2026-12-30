#pragma once

// Ordinary controller inputs for a private new-game acceptance test. This
// code can select menu rows but cannot write hero properties or plot flags.
#include "session.h"
#include <stdexcept>

namespace dao::vita::adventure {
struct CreationInput {
    unsigned presses{}, previewDraws{}, screens{};
    int gender{}, classId{};
};

inline CreationInput createThroughMenus(Session &game, Renderer &renderer, int gender, int classId,
                                       const std::function<void()> &poll={})
{
    using Key=Creator::Key;
    using Page=Creator::Page;
    CreationInput test;
    Frame frame;
    auto requirePage=[&](Page page) -> const Creator & {
        const auto *creator=game.creator();
        if (!creator || creator->page()!=page) throw std::runtime_error("UNEXPECTED CREATION SCREEN");
        return *creator;
    };
    auto draw=[&] {
        game.creationFrame(renderer,frame,960,544);
        if (frame.ui.empty() || frame.ui.size()>4096) throw std::runtime_error("INVALID CREATION UI");
        renderer.render(frame);
        ++test.screens;
    };
    auto key=[&](Key button) {
        if (poll) poll();
        if (++test.presses>128) throw std::runtime_error("CHARACTER INPUT LIMIT");
        game.creationKey(button);
        if (!game.lastError().empty()) throw std::runtime_error(game.lastError());
    };
    auto choose=[&](Page page,std::size_t row) {
        const auto &panel=requirePage(page).panel();
        if (row>=panel.rowCount()) throw std::runtime_error("MISSING CREATION ROW");
        while (panel.selected()!=row) key(panel.selected()<row ? Key::down : Key::up);
        draw();
        key(Key::confirm);
    };
    choose(Page::entry,0);
    choose(Page::summary,0);
    choose(Page::gender,gender==creation::female);
    choose(Page::summary,1);
    choose(Page::profession,classId==creation::rogue);
    choose(Page::summary,2);
    choose(Page::appearance,0);
    requirePage(Page::model);
    draw();
    test.previewDraws=unsigned(frame.batches.size());
    if (!test.previewDraws) throw std::runtime_error("EMPTY CHARACTER PREVIEW");
    key(Key::confirm);
    choose(Page::summary,8);
    choose(Page::summary,9);
    const auto draft=requirePage(Page::review).draft();
    choose(Page::review,0);
    const auto *result=game.character();
    if (!result || !game.busy() || game.creator() || result->identity.gender!=gender ||
        result->identity.classId!=classId || result->identity.name!=draft.identity.name ||
        result->identity.preset!=draft.identity.preset || result->identity.soundset!=draft.identity.soundset)
        throw std::runtime_error("CREATED HERO DOES NOT MATCH REQUEST");
    test.gender=gender;
    test.classId=classId;
    return test;
}
} // namespace dao::vita::adventure
