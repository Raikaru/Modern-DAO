#include "play.h"
#include "creation_input.h"
#include "checkpoint/identity.h"

#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;
namespace cp=dao::vita::adventure::checkpoint;
using Key=Play::Key;

void check(bool condition,const char *reason)
{
    if (!condition) throw std::runtime_error(reason);
}
struct Display final : Renderer {
    unsigned uploads=0;
    void upload(const Upload &data) override {
        check(data.header.vertices && data.vertices,"Empty upload");
        ++uploads;
    }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &,dao::gfx::Image *) override { return {}; }
};

Play::Action pauseChoice(Play &play,unsigned row)
{
    play.pause();
    const auto &panel=play.game().activePanel();
    for (unsigned i=0;i<16 && panel.selected()!=row;++i) play.press(Key::down);
    check(panel.selected()==row,"Missing save or load in pause");
    return play.press(Key::confirm);
}

void exercise(const std::string &root,const std::string &slots)
{
    Display screen;
    constexpr unsigned slot=1;
    unsigned firstStamp=0,latestStamp=0;
    std::uint64_t generation=0;
    auto content=[&]{return Files::read(root,8u<<20);};
    const auto fresh=content().templates.has_value();
    {
        Play play(content(),slots);
        auto &game=play.game();
        if (fresh) createThroughMenus(game,screen,creation::female,creation::rogue);
        check(play.finish(screen) && play.recording(),"Unable to record the first transition");
        play.tick({});
        check(!fresh || game.conversing(),"Expected a dialogue checkpoint");
        firstStamp=cp::snapshot(game);
        generation=play.save(slot);
        if (fresh) answerOpening(game,play,[]{});
        Input move;
        move.forward=.75f;
        for (unsigned n=0;n<12;++n) play.tick(move);
        check(game.scene().stats().travelled>0 && !game.busy() && !game.paused(),"Walk failed");
        check(pauseChoice(play,6)==Play::Action::save,"Save button ignored");
        latestStamp=cp::snapshot(game);
        check(latestStamp!=firstStamp && play.save(slot)==generation+1,"New save not published");
        check(play.inspect(slot).hasPrevious,"Last complete save lost");
        std::printf("mode=%s ticks=%u events=%u bytes=%u\n",fresh?"origin":"import",
                    play.inspect(slot).ticks,play.events(),play.bytes());
    }

    // Load from disk in a new session, including the final creation draft.
    Play reopened(content(),slots);
    const auto uploads=screen.uploads;
    reopened.load(slot,screen);
    check(screen.uploads==uploads+1 && cp::snapshot(reopened.game())==latestStamp,
          "Resume did not restore the active scene");
    check(!fresh || (reopened.game().character() && reopened.game().stats().areaPostExit==1 &&
                    reopened.game().stats().replies==5),"Lost opening progress");
    reopened.tick({});
    check(cp::snapshot(reopened.game())!=latestStamp,"Restored session has no simulation");
    check(pauseChoice(reopened,7)==Play::Action::load,"Load button ignored");
    reopened.load(slot,screen,true);
    check(cp::snapshot(reopened.game())==firstStamp,"Previous generation differs");
    if (fresh) answerOpening(reopened.game(),reopened,[]{});
    check(!reopened.game().paused() && reopened.recording(),"Unable to continue from older save");

    // A correct file checksum alone cannot establish that the original
    // game state was recreated. A mismatched final state must be rejected
    // without touching the live session or renderer.
    cp::Store testStore(slots);
    auto invalid=testStore.load(slot,cp::identify(content(),Play::revision));
    testStore.save(2,invalid.journal,invalid.finalStamp^1u);
    const auto before=cp::snapshot(reopened.game()),resident=screen.uploads;
    bool rejected=false;
    try { reopened.load(2,screen); }
    catch (const std::runtime_error &) { rejected=true; }
    check(rejected && screen.uploads==resident && cp::snapshot(reopened.game())==before,
          "Rejected save changed the playable session");
    check(reopened.save(slot)>generation+1,"Cannot save after loading");
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==3,"Expected a private campaign and test-output directory");
    exercise(argv[1],argv[2]);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
