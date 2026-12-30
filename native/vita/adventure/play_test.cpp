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
        const auto entryV1=cp::snapshot(game,1);
        play.tick({});
        check(!fresh || game.conversing(),"Expected a dialogue checkpoint");
        firstStamp=cp::snapshot(game);
        generation=play.save(slot);
        {
            // A disk journal from the earlier simulation keeps its exact
            // transition and final checksums until both have been checked.
            cp::Store store(slots);
            const auto current=cp::identify(content(),Play::revision);
            auto saved=store.load(slot,current);
            cp::Journal old(cp::identify(content(),1),saved.journal.draft());
            cp::Event entry;
            cp::Cursor cursor(saved.journal);
            check(cursor.next(entry) && entry.kind==cp::Kind::transition,"Missing first transition");
            old.transition(entry.area,entry.committed,entryV1);
            old.tick(cp::Controls{});
            store.save(3,old,cp::snapshot(game,1));
            check(store.inspect(3,current).status==cp::Status::incompatible &&
                  play.inspect(3).status==cp::Status::ready,"Legacy replay requires explicit migration");
            Play migrated(content(),slots);
            migrated.load(3,screen);
            check(cp::snapshot(migrated.game(),1)==cp::snapshot(game,1),"Legacy replay changed the first scene");
            // Only a new game has accrued the passive recovery clock at
            // this point. Restore the exact state at the legacy boundary.
            const auto migratedStamp=cp::snapshot(migrated.game());
            migrated.save(3);
            check(store.load(3,current).journal.legacyTicks()==1,"Recovery boundary lost on migration");
            check(store.inspect(3,current).status==cp::Status::ready &&
                  migrated.inspect(3).hasPrevious,"Migrated slot lost the older save");
            migrated.load(3,screen);
            check(cp::snapshot(migrated.game())==migratedStamp,"New transition checksum not recorded");
            migrated.load(3,screen,true);
            check(cp::snapshot(migrated.game())==migratedStamp,"Older save no longer usable");
            if (!migrated.game().paused()) {
                for (unsigned tick=0;tick<35 && !migrated.game().paused();++tick)
                    migrated.tick({});
                const auto continued=cp::snapshot(migrated.game());
                migrated.save(4);
                check(store.load(4,current).journal.legacyTicks()==1,"Recovery suppressed after resuming");
                migrated.load(4,screen);
                check(cp::snapshot(migrated.game())==continued,"Continuation changed after reload");
            }
            auto foreign=current;
            foreign.seed[1]^=1;
            check(store.inspect(3,foreign,1).status==cp::Status::incompatible &&
                  !store.inspect(3,foreign,1).hasPrevious,"Migration accepted another random stream");
        }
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
