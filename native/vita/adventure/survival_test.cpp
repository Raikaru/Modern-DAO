#include "creation_input.h"
#include "play.h"
#include "survival_recording.h"
#include "Game/ScriptConstants.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;

void check(bool ok,const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

struct Display final : Renderer {
    void upload(const Upload &u) override { check(u.vertices && u.header.instances,"Missing scene upload"); }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &,dao::gfx::Image *) override { return {}; }
};

void healthy(const Session &game)
{
    const auto &stats=game.stats();
    if (stats.eventErrors || stats.triggerErrors || stats.ordersDeferred || stats.pendingReceivers)
        throw std::runtime_error("Incomplete encounter. "+game.lastError());
}

struct Player {
    unsigned id,slot;
    Vec3 feet;
    bool frozen;

    explicit Player(const Session &game) : id(game.controlled()),slot(game.scene().focusedParty()),
        feet(game.scene().partyFeet(slot)),frozen(game.scene().motionPaused(MotionActor::party(slot)))
    {
        check(game.party().party.at(slot).id==id,"Camera lost the controlled actor");
    }
};

struct Encounter {
    std::string_view scenario;
    unsigned handover{},blocked{},released{};
    float distance{};

    void tick(Play &play,Input input,unsigned tick)
    {
        auto &game=play.game();
        check(!game.paused(),"Unexpected panel during gameplay");
        const Player before(game);
        play.tick(input);
        if (game.busy()) return;
        const Player after(game);
        if (before.id!=after.id && game.incapacitated(before.id)) {
            check(!game.incapacitated(after.id),"Selected an incapacitated party member");
            const bool hero=before.id==game.leaderId();
            if ((hero && scenario=="hero-down") || (!hero && scenario=="ally-down"))
                handover=tick;
        }
        if (before.id!=after.id || (!input.right && !input.forward)) return;
        const float delta=std::hypot(after.feet.x-before.feet.x,after.feet.y-before.feet.y);
        if (handover) distance+=delta;
        if (scenario!="paralyze") return;
        if (before.frozen && after.frozen) {
            check(delta<.0001f,"A paralyzed party member walked");
            ++blocked;
        } else if (blocked && !after.frozen) {
            if (!released) released=tick;
            distance+=delta;
        }
    }
};

void recover(Play &play,Renderer &display)
{
    const auto &game=play.game();
    check(game.mode()==ScriptConst::GM_DEAD && game.paused() && !game.capturedOnDeath() &&
          game.activePanel().rowCount()==1,"Missing defeat panel");
    for (const auto &actor : game.party().party)
        check(game.incapacitated(actor.id),"Living party member on defeat panel");
    const auto autosave=play.inspect(Play::automatic);
    check(game.stats().autosaveRequests && autosave.status==checkpoint::Status::ready &&
          autosave.ticks>0 && autosave.ticks<route::ticks,
          "No earlier autosave available");
    bool rejected=false;
    try { play.save(1); } catch (const std::runtime_error &) { rejected=true; }
    check(rejected,"Defeat could overwrite a playable save");
    check(play.press(Play::Key::confirm)==Play::Action::load && game.paused() &&
          play.inspect(Play::automatic).generation==autosave.generation,
          "Defeat changed the autosave or failed to open Load");
    play.load(Play::automatic,display);
    const auto &restored=play.game();
    check(!restored.incapacitated(restored.controlled()) && restored.mode()!=ScriptConst::GM_DEAD,
          "Autosave restored a defeated party");
    const Player before(restored);
    Input input;
    input.forward=.75f;
    for (unsigned i=0;i<20;++i) play.tick(input);
    const Player after(restored);
    check(before.id==after.id && std::hypot(after.feet.x-before.feet.x,after.feet.y-before.feet.y)>.1f,
          "Controls unavailable after loading the autosave");
    healthy(restored);
    std::printf("Defeat at %u ticks. Recovered from %u ticks.\n",route::ticks,autosave.ticks);
}

void verify(Play &play,Renderer &display,const Encounter &result)
{
    const auto &game=play.game();
    check(game.stats().npcAttacks && game.stats().healthDrops,"Missing hostile encounter");
    if (result.scenario=="defeat") return recover(play,display);
    if (result.scenario=="paralyze") {
        check(result.blocked && result.released && !Player(game).frozen,"Missing paralysis or release");
    } else {
        check(result.handover && game.stats().partyDeaths,"Missing death handover");
        check((game.controlled()!=game.leaderId())==(result.scenario=="hero-down"),
              "Control returned to the fallen party member");
    }
    check(!game.incapacitated(game.controlled()) && result.distance>.1f,"No movement after recovery");
    const auto stamp=checkpoint::snapshot(game);
    const auto controlled=game.controlled();
    play.save(3);
    play.load(3,display);
    const auto &restored=play.game();
    check(Player(restored).id==controlled && checkpoint::snapshot(restored)==stamp,
          "Journal failed to restore the selected actor and simulation");
    healthy(restored);
    std::printf("Ticks %u, handover %u, blocked %u, release %u, travel %.3f m.\n",
                route::ticks,result.handover,result.blocked,result.released,result.distance);
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==4,"Expected a converted origin, isolated slot directory and scenario");
    Display display;
    Play play(Files::read(argv[1],8u<<20),argv[2]);
    auto &game=play.game();
    createThroughMenus(game,display,creation::female,creation::rogue);
    check(play.finish(display),"Could not enter the campaign");
    Encounter result{argv[3]};
    unsigned ticks=0;
    for (const auto &span : route::recording) {
        for (unsigned repeat=0;repeat<span.count;++repeat) {
            if (span.input<2) {
                Input input;
                input.right=span.right/1000.f;
                input.forward=span.forward/1000.f;
                input.inspect=span.input==1;
                result.tick(play,input,++ticks);
            } else if (span.input==9) {
                check(play.quickAttack(),"Attack rejected");
            } else if (span.input==8) {
                check(!game.paused(),"Already paused");
                play.pause();
            } else {
                check(game.paused() && play.press(Play::Key(span.input-2))==Play::Action::none,
                      "Unexpected menu action");
            }
            if (game.busy()) check(play.finish(display),"Could not finish travel");
            healthy(game);
        }
    }
    check(ticks==route::ticks,"Incomplete recording");
    verify(play,display,result);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
