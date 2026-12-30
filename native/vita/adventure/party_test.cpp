#include "creation_input.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;

void check(bool ok,const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

struct Display final : Renderer {
    void upload(const Upload &data) override { check(data.vertices && data.header.instances,"Missing models"); }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &,dao::gfx::Image *) override { return {}; }
};

void recruit(Session &game,Display &display,int gender,int profession)
{
    createThroughMenus(game,display,gender,profession);
    check(game.finish(display),"Cannot enter the origin");
    answerOpening(game,[]{});
    // First two segments of the forest encounter recording. Leaving the
    // conversation area triggers recruitment through the original scripts.
    for (unsigned i=0;i<38;++i) game.tick({});
    Input walk;
    walk.right=.949f;
    walk.forward=.275f;
    for (unsigned i=0;i<60;++i) game.tick(walk);
    check(game.party().party.size()==2 && game.scene().partySize()==2,"Companion did not join");
}

void control(const char *directory,int gender,int profession)
{
    Display display;
    Session game(Files::read(directory,8u<<20));
    recruit(game,display,gender,profession);
    const auto hero=game.leaderId();
    const auto ally=game.party().party.at(1).id;
    auto level=[&]() -> std::optional<int> {
        const auto *row=game.approval(ally);
        return row ? std::optional<int>(row->level) : std::nullopt;
    };
    const auto before=level();
    const auto &stats=game.stats();
    const auto events=stats.actorEvents;
    check(game.controlled()==hero && game.canSelectParty(ally) && game.canSelectParty(hero),
          "Invalid initial party control");
    check(!game.canSelectParty(~0u) && !game.selectParty(~0u) && !game.selectParty(hero),
          "Invalid or duplicate selection accepted");
    check(game.cycleParty(-1) && game.controlled()==ally && game.leaderId()==hero &&
          game.cycleParty(1) && game.controlled()==hero,"Cycle changed roster or skipped companion");
    check(game.selectParty(ally,true) && game.controlled()==hero &&
          game.selectParty(hero,true) && game.controlled()==ally &&
          !game.selectParty(ally,true),"Group selection lost its controlled actor");
    check(stats.actorEvents==events,"Cycling or grouping raised a manual event");
    check(game.selectParty(hero) && game.controlled()==hero &&
          game.selectParty(ally) && game.controlled()==ally &&
          game.selectParty(hero) && game.controlled()==hero,"Manual selection failed");
    check(stats.actorEvents==events+3 && level()==before,"Selection event or approval mismatch");
    for (unsigned i=0;i<40;++i) game.tick({});
    if (stats.eventErrors || stats.triggerErrors || stats.ordersDeferred || stats.pendingReceivers)
        throw std::runtime_error("Selection script failed: "+game.lastError());
    check(game.party().party.at(1).id==ally && game.leaderId()==hero,"Roster changed on selection");
    using Key=ui::Panel::Key;
    auto selectFromRoster=[&](unsigned id) {
        game.pause();
        game.press(Key::down);
        game.press(Key::confirm);
        if (id==ally) game.press(Key::down);
        game.press(Key::confirm);
        check(!game.paused() && game.controlled()==id,"Party menu failed to switch actor");
        check(game.scene().focusedParty()==unsigned(id==ally),"Camera did not follow selected actor");
    };
    selectFromRoster(ally);
    const auto initial=game.scene().partyFeet(1),player=game.scene().partyFeet(0);
    Input stick;
    stick.right=.8f;
    for (unsigned i=0;i<8;++i) game.tick(stick);
    const auto after=game.scene().partyFeet(1),heroAfter=game.scene().partyFeet(0);
    check(std::hypot(after.x-initial.x,after.y-initial.y)>.1f &&
          std::hypot(heroAfter.x-player.x,heroAfter.y-player.y)<.001f,
          "Companion movement controlled the wrong capsule");
    selectFromRoster(hero);
    check(!stats.eventErrors && !stats.triggerErrors && !stats.ordersDeferred,"Party command failed");
    std::printf("gender=%d class=%d selection_events=5 approval_enabled=%d\n",
                gender,profession,int(bool(before)));
}
} // namespace

int main(int argc,char **argv)
try {
    check(argc==2,"Expected a private origin directory");
    for (int gender : {1,2})
        for (int profession : {1,3}) control(argv[1],gender,profession);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
