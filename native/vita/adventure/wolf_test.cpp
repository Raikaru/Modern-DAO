#include "creation_input.h"
#include "play.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;

void check(bool ok,const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

struct Display final : Renderer {
    void upload(const Upload &u) override { check(u.vertices && u.header.instances,"Missing actor upload"); }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &,dao::gfx::Image *) override { return {}; }
};

void advance(Play &play,Input controls = {})
{
    auto &game=play.game();
    check(!game.paused() && !game.busy(),"Unexpected modal or transition");
    play.tick(controls);
    const auto &p=game.stats();
    if (p.triggerErrors || p.eventErrors || p.ordersDeferred || p.pendingReceivers)
        throw std::runtime_error("Encounter failed: "+game.lastError());
}

void walk(Play &play)
{
    // Recorded analog positions and fixed ticks from the opening dialogue
    // to the first forest encounter. Terrain, collisions and triggers stay live.
    struct Segment { int x,y; unsigned ticks; };
    const Segment inputs[]={{0,0,38},{949,275,60},{752,645,98},{996,57,185},{705,705,209},
                            {192,973,27},{-564,815,84},{-973,221,119},{-701,701,30},{-991,103,128}};
    for (auto step : inputs) {
        Input input;
        input.right=step.x/1000.f;
        input.forward=step.y/1000.f;
        for (unsigned i=0;i<step.ticks;++i) advance(play,input);
    }
}

void attack(Play &play)
{
    auto &game=play.game();
    using Key=ui::Panel::Key;
    const auto targets=game.opponents();
    auto choice=std::find_if(targets.begin(),targets.end(),[](const auto &t) {
        return t.visible && t.inReach;
    });
    if (choice==targets.end()) return;
    const unsigned before=game.stats().attackOrders;
    play.pause();
    check(game.paused(),"Cannot open the campaign menu");
    for (unsigned i=0;i<5;++i) play.press(Key::down);
    play.press(Key::confirm);
    check(!game.activePanel().showingText() && game.activePanel().rowCount()==targets.size(),
          "Attack menu disagrees with live opponents");
    for (auto it=targets.begin();it!=choice;++it) play.press(Key::down);
    play.press(Key::confirm);
    check(!game.paused() && game.stats().attackOrders==before+1,"Attack command rejected");
}

void enter(Play &play,Display &display,int gender,int profession)
{
    createThroughMenus(play.game(),display,gender,profession);
    check(play.finish(display) && play.recording(),"Cannot enter the origin area");
    answerOpening(play.game(),play,[]{});
}

void recover(Play &play,Display &display,checkpoint::Info autosave,float initialHp)
{
    check(play.inspect(Play::automatic).generation==autosave.generation,
          "Battle overwrote the campaign autosave");
    play.load(Play::automatic,display);
    const auto &game=play.game();
    check(play.recording() && !game.paused() && game.mode()==ScriptConst::GM_EXPLORE &&
          game.health(game.leaderId())==initialHp && !game.stats().partyDeaths &&
          !game.stats().hostileDeaths && !game.stats().attackOrders,
          "Autosave did not restore the pre-combat state");
    const auto start=game.scene().stats().travelled;
    Input step;
    step.forward=.75f;
    for (unsigned i=0;i<15;++i) advance(play,step);
    check(game.scene().stats().travelled>start,"No movement after loading the autosave");
}

void victory(const char *directory,const char *slots,int gender,int profession)
{
    Display display;
    Play play(Files::read(directory,8u<<20),slots);
    const auto before=play.inspect(Play::automatic).generation;
    enter(play,display,gender,profession);
    auto &game=play.game();
    const auto hero=game.leaderId();
    const auto hp=game.health(hero);
    const auto xp=game.experience(hero);
    check(xp && hp && *hp>0,"Missing starting experience or health");
    walk(play);
    const auto autosave=play.inspect(Play::automatic);
    check(autosave.status==checkpoint::Status::ready && autosave.generation>before &&
          autosave.hasDraft,"No new campaign autosave");
    check(game.placedInventory()!=nullptr,"Missing actor placements");
    std::vector<unsigned> wolves;
    for (const auto &[id,actor] : game.placedInventory()->templateActors)
        if (actor.resource=="wolf") wolves.push_back(id);
    check(wolves.size()==2 && !game.incapacitated(wolves[0]) && !game.incapacitated(wolves[1]),
          "First encounter did not start with two live wolves");

    // Select each wolf at most once. The real command-completion handler
    // must then choose follow-up swings, including after interruptions.
    const auto &p=game.stats();
    bool followup=false,wounded=false;
    unsigned elapsed=0,rewards=0;
    float lastXp=*xp;
    auto step=[&] {
        advance(play);
        if (const auto award=game.experience(hero); award && *award>lastXp) {
            lastXp=*award;
            ++rewards;
        }
    };
    for (;elapsed<2400;++elapsed) {
        const unsigned slain=unsigned(game.incapacitated(wolves[0]))+unsigned(game.incapacitated(wolves[1]));
        if (slain==2) break;
        const auto current=game.health(hero);
        check(current && *current>=1,"Party leader was incapacitated");
        wounded|=*current<*hp;
        const auto *queue=game.actorOrders().find(hero);
        if (queue && queue->action && queue->action->command.type==ScriptConst::COMMAND_TYPE_ATTACK &&
            !queue->action->command.playerIssued) followup=true;
        if (p.attackOrders<=slain && (!queue || (!queue->action && queue->waiting.empty()))) attack(play);
        step();
    }
    check(elapsed<2400 && followup,"Scripted attacks did not resolve the encounter");
    // Let the campaign calculate each award. Count the
    // independent grants and ensure that neither wolf awards XP twice.
    for (unsigned i=0;i<120;++i) step();
    check(rewards==2 && lastXp>*xp,"Incorrect encounter experience");
    check(p.attackOrders && p.attackOrders<=2 && p.npcAttacks && p.healthDrops && wounded,
          "Missing exchange of attacks and damage");
    check(p.hostileDeaths==2 && !p.partyDeaths,"Incorrect death event count");
    check(game.incapacitated(wolves[0]) && game.incapacitated(wolves[1]),"Unexpected revival");
    // Allow each original three-second recovery period to run to completion.
    for (unsigned i=0;i<1200 && (i<90 || game.health(hero)!=hp);++i) advance(play);
    check(game.experience(hero)==lastXp,"Repeated experience from resolved deaths");
    check(game.mode()==ScriptConst::GM_EXPLORE && game.health(hero)==hp,
          "Party did not leave combat and recover");
    std::printf("gender=%d class=%d encounter=%u attacks=%u enemy=%u changes=%u xp_gain=%.0f hp=%.0f\n",
                gender,profession,elapsed,p.attackOrders,p.npcAttacks,p.healthDrops,lastXp-*xp,*hp);
    recover(play,display,autosave,*hp);
}

} // namespace

int main(int argc,char **argv) try
{
    check(argc==3,"Expected a converted origin and a private test save directory");
    for (int gender : {creation::male,creation::female})
        for (int profession : {creation::warrior,creation::rogue})
            victory(argv[1],argv[2],gender,profession);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
