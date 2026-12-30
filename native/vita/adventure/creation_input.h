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

// Exercise the ordinary dialogue UI. Use the first available reply,
// confirming any text that needs a second page. Never write a plot,
// move a character or call the interpreter directly from the test.
struct OpeningInput {
    unsigned buttons{}, choices{}, pages{}, items{};
};

template<class Controls>
OpeningInput answerOpening(Session &game,Controls &controls,const std::function<void()> &present)
{
    using Key=ui::Panel::Key;
    OpeningInput test;
    controls.tick({});
    if (!game.conversing() || !game.paused() || game.stats().areaPostExit || !game.pendingEvents())
        throw std::runtime_error("MISSING OPENING SCENE");
    while (game.conversing()) {
        if (game.busy() || !game.paused() || ++test.buttons>128)
            throw std::runtime_error("INTERRUPTED DIALOGUE");
        present();
        if (game.activePanel().showingText()) ++test.pages;
        else ++test.choices;
        controls.press(Key::confirm);
        if (game.stats().eventErrors) throw std::runtime_error(game.lastError());
    }
    // Resume through the normal 30 Hz path. Queued POSTLOADEXIT and
    // inventory notifications are delivered in their original order.
    controls.tick({});
    if (!game.inventory() || game.busy() || game.paused() || !game.stats().areaPostExit ||
        game.stats().replies!=test.choices || !test.choices || game.stats().eventErrors ||
        game.stats().pendingReceivers || game.stats().triggerErrors)
        throw std::runtime_error("ORIGIN DID NOT RESUME");
    test.items=unsigned(game.inventory()->items.size());
    return test;
}

inline OpeningInput answerOpening(Session &game,const std::function<void()> &present)
{
    return answerOpening(game,game,present);
}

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
