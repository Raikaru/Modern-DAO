#include "play.h"
#include "controls.h"
#include "area/hud.h"
#include "saves.h"
#include "creation_input.h"
#include "checkpoint/identity.h"

#include <cstdio>
#include <filesystem>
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

void handheldButtons()
{
    check(saveCaption({"F\xc3\xabra","pre200ar_korcari_wilds"})=="FEra   korcari wilds",
          "Accented name or area caption changed");
    auto longName=saveCaption({std::string(32,'N'),std::string(61,'A')});
    check(longName.size()==52 && longName.substr(17,7)=="...   A" &&
          longName.substr(49)=="...","Slot caption exceeded its panel");
    check(saveCaption({"A\nB","custom_name"})=="A B   custom name",
          "A saved name affected the panel layout");
    constexpr CampaignButtons keys{1,2,4,8,16,32,64,128,256};
    using Action=CampaignButtons::Action;
    check(keys.action(keys.down|keys.up)==Action::none && keys.key(keys.down)==Key::down &&
          keys.key(keys.up)==Key::up,"Menu arrows invoked an explorer action");
    check(keys.action(keys.start|keys.leftTrigger)==Action::pause &&
          keys.action(keys.start|keys.select)==Action::pause,"Start did not take priority");
    check(keys.key(keys.leftTrigger)==Key::pageUp && keys.key(keys.rightTrigger)==Key::pageDown &&
          keys.key(keys.cross|keys.down)==Key::confirm && keys.key(keys.circle|keys.cross)==Key::cancel,
          "Incorrect menu mapping");
    for (unsigned button : {keys.select,keys.link}) {
        const auto action=keys.action(button);
        check(action==(button==keys.link ? Action::linked : Action::explorer),"Wrong exit destination");
        LeaveCampaign cancel(action),keep(action),leave(action);
        check(cancel.press(Key::cancel)==false && keep.press(Key::confirm)==false,
              "An unconfirmed exit lost the active game");
        check(!leave.press(Key::down) && leave.press(Key::confirm)==true,"Cannot confirm leaving");
    }
}

Play::Action pauseChoice(Play &play,unsigned row)
{
    play.pause();
    const auto &panel=play.game().activePanel();
    play.press(Key::pageDown);
    if (row==7) play.press(Key::down);
    check(panel.selected()==row && panel.firstVisible()>0,"Missing save or load on pause page two");
    return play.press(Key::confirm);
}

void checkStartup(const Play &play)
{
    using Mode=Saves::Mode;
    using Result=Saves::Result;
    Saves picker(play,Mode::startup);
    check(picker.result()==Result::browsing && picker.panel().rowCount()==cp::slotCount+1,
          "Startup did not offer local checkpoints");
    picker.press(Key::confirm);
    check(picker.result()==Result::browsing,"Accidental new campaign");
    picker.press(Key::cancel);
    check(picker.panel().selected()==0,"Lost starting row after cancelling");
    picker.press(Key::confirm);
    picker.press(Key::down);
    picker.press(Key::confirm);
    check(picker.result()==Result::start,"Cannot deliberately start a new campaign");

    Saves cancelled(play,Mode::startup);
    cancelled.press(Key::cancel);
    check(cancelled.result()==Result::back,"Cancelled startup launched a new campaign");
}

void selectFile(Saves &picker,unsigned row,unsigned confirmation)
{
    for (unsigned i=0;i<row;++i) picker.press(Key::down);
    check(picker.panel().selected()==row,"Save browser row mismatch");
    picker.press(Key::confirm);
    check(picker.result()==Saves::Result::browsing,"Confirmation was skipped");
    picker.press(Key::cancel);
    check(picker.panel().selected()==row,"Cancelled confirmation changed the selected slot");
    picker.press(Key::confirm);
    for (unsigned i=0;i<confirmation;++i) picker.press(Key::down);
    picker.press(Key::confirm);
}

void exercise(const std::string &root,const std::string &slots)
{
    handheldButtons();
    Display screen;
    constexpr unsigned slot=1;
    unsigned firstStamp=0,latestStamp=0;
    std::uint64_t generation=0;
    auto content=[&]{return Files::read(root,8u<<20);};
    const auto fresh=content().templates.has_value();
    {
        Play play(content(),slots);
        auto &game=play.game();
        // Exercise both startup paths, even when the other tests already
        // wrote checkpoints into this output directory.
        const auto empty=std::filesystem::path(slots)/"startup";
        std::filesystem::create_directories(empty);
        {
            Play onboarding(content(),empty.string());
            check(Saves(onboarding,Saves::Mode::startup).result()==Saves::Result::start,
                  "Empty storage should open character creation");
        }
        const auto bad=std::filesystem::path(slots)/"unreadable";
        std::filesystem::create_directories(bad/"slot1-a.dvj");
        {
            Play inaccessible(content(),bad.string());
            Saves browser(inaccessible,Saves::Mode::save);
            browser.press(Key::confirm);
            check(browser.result()==Saves::Result::browsing && browser.panel().rowCount()==cp::slotCount-1,
                  "Unreadable file offered as an empty slot");
            browser.press(Key::down);
            browser.press(Key::confirm);
            check(browser.result()==Saves::Result::save && browser.slot()==2,
                  "One unreadable file hid healthy slots");
        }
        if (fresh) createThroughMenus(game,screen,creation::female,creation::rogue);
        check(play.finish(screen) && play.recording(),"Unable to record the first transition");
        const auto entryV1=cp::snapshot(game,1);
        Frame controls;
        drawHud(controls,game.scene(),{Overlay::Mode::controls,480,272});
        check(!controls.ui.empty() && controls.ui.size()<4096,"Campaign controls missing or clipped");
        bool footer=false;
        for (const auto &rect : controls.ui) {
            check(rect.x+rect.w<=960 && rect.y+rect.h<=544,"Campaign controls off screen");
            footer|=rect.y>=500;
        }
        check(footer && cp::snapshot(game,1)==entryV1,"Control overlay incomplete or advanced gameplay");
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
        Saves writing(play,Saves::Mode::save);
        selectFile(writing,0,1);
        check(writing.result()==Saves::Result::save && writing.slot()==slot &&
              play.inspect(slot).generation==generation,"Overwriting selected the wrong slot");
        check(latestStamp!=firstStamp && play.save(writing.slot())==generation+1,"New save not published");
        check(play.inspect(slot).hasPrevious,"Last complete save lost");
        std::printf("mode=%s ticks=%u events=%u bytes=%u\n",fresh?"origin":"import",
                    play.inspect(slot).ticks,play.events(),play.bytes());
    }

    // Load from disk in a new session, including the final creation draft.
    Play reopened(content(),slots);
    const auto uploads=screen.uploads;
    checkStartup(reopened);
    const auto summary=reopened.describe(slot);
    check(summary.info.hasPrevious && !summary.current.area.empty() &&
          summary.current.area==summary.previous.area &&
          (!fresh || (!summary.current.hero.empty() && summary.current.hero==summary.previous.hero)),
          "Missing names or latest committed area in slot browser");
    Saves startup(reopened,Saves::Mode::startup);
    selectFile(startup,2,1);
    check(startup.result()==Saves::Result::load && startup.slot()==slot && !startup.previous(),
          "Startup did not select the newest save");
    reopened.load(startup.slot(),screen,startup.previous());
    check(screen.uploads==uploads+1 && cp::snapshot(reopened.game())==latestStamp,
          "Resume did not restore the active scene");
    check(!fresh || (reopened.game().character() && reopened.game().stats().areaPostExit==1 &&
                    reopened.game().stats().replies==5),"Lost opening progress");
    reopened.tick({});
    check(cp::snapshot(reopened.game())!=latestStamp,"Restored session has no simulation");
    check(pauseChoice(reopened,7)==Play::Action::load,"Load button ignored");
    Saves backup(reopened,Saves::Mode::load);
    selectFile(backup,1,2);
    check(backup.result()==Saves::Result::load && backup.slot()==slot && backup.previous(),
          "Load picker did not select the previous save");
    reopened.load(backup.slot(),screen,backup.previous());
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
    Saves failed(reopened,Saves::Mode::startup);
    selectFile(failed,3,1);
    check(failed.result()==Saves::Result::load && failed.slot()==2,"Wrong test slot");
    bool rejected=false;
    try { reopened.load(failed.slot(),screen); }
    catch (const std::runtime_error &) { rejected=true; }
    check(rejected && screen.uploads==resident && cp::snapshot(reopened.game())==before,
          "Rejected save changed the playable session");
    failed.retry(reopened);
    check(failed.result()==Saves::Result::browsing && failed.panel().selected()==3,
          "Failed load lost the selected slot");
    failed.press(Key::up);
    failed.press(Key::confirm);
    failed.press(Key::down);
    failed.press(Key::confirm);
    check(failed.result()==Saves::Result::load && failed.slot()==slot,"Cannot recover via another slot");
    reopened.load(failed.slot(),screen,failed.previous());
    check(cp::snapshot(reopened.game())==latestStamp,"Retry changed the valid save");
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
