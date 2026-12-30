#include "creation_input.h"

#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;

void check(bool condition,const char *error)
{
    if (!condition) throw std::runtime_error(error);
}

struct Display final : Renderer {
    void upload(const Upload &u) override { check(u.vertices && u.header.instances,"Missing actor upload"); }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &,dao::gfx::Image *) override { return {}; }
};

void exercise(const char *root)
{
    Display display;
    Session game(Files::read(root,8u<<20));
    createThroughMenus(game,display,creation::female,creation::rogue);
    check(game.finish(display),"Cannot enter the origin area");

    // Select the second reply at the fourth choice through the real menu.
    // No object ID, placement, plot bit or command is injected.
    unsigned choices=0;
    answerOpening(game,[&] {
        if (!game.activePanel().showingText() && ++choices==4)
            game.press(ui::Panel::Key::down);
    });
    check(choices==5,"Unexpected opening dialogue");
    const auto &scene=game.scene();
    constexpr unsigned reaction=250,corpse=3;
    unsigned slot=world::unknown,owner=world::unknown;
    for (unsigned i=0;i<scene.pack().population.count;++i) {
        if (!scene.animationActive(MotionActor::resident(i),reaction)) continue;
        check(slot==world::unknown,"Ambiguous reaction");
        slot=i;
    }
    for (const auto &[id,queue] : game.actorOrders().actors) {
        if (!queue.action || queue.action->playing!=int(reaction)) continue;
        check(owner==world::unknown,"Ambiguous death command");
        owner=id;
    }
    check(slot!=world::unknown && owner!=world::unknown,"Missing scripted death");

    const auto actor=MotionActor::resident(slot);
    const auto &p=game.stats();
    unsigned looping=0,posted=0,events=0;
    Frame frame;
    for (unsigned tick=0;tick<120;++tick) {
        if (p.eventErrors || p.triggerErrors || p.ordersDeferred || p.pendingReceivers)
            throw std::runtime_error("Scripted death failed  "+game.lastError());
        check(!game.busy() && !game.paused(),"Death interrupted play");
        const auto &action=game.actorOrders().actors.at(owner).action;
        check(action && !action->suspended && action->subactions.size()==1,"Lost death action");
        const auto &step=action->subactions.front();
        check(step.durationMs==2100,"Unexpected death timing");
        const bool sent=step.flags.size()>1 && step.flags[1];
        check(sent==(step.elapsedMs>=step.durationMs),"Early or missing death event");
        if (sent && !posted) {
            check(game.pendingEvents(),"Death callback was not queued");
            posted=tick;
            events=p.actorEvents;
        } else if (posted && tick==posted+1) {
            check(p.actorEvents>events,"Death callback did not reach the actor");
        }
        if (scene.animationActive(actor,corpse)) ++looping;
        else check(!looping && scene.animationActive(actor,reaction),"Missing or interrupted corpse pose");
        // Reading interpolated render state cannot advance the command.
        if (tick>=60 && tick<=66) {
            game.prepare(frame,960,544,.5f);
            game.prepare(frame,960,544,1.f);
        }
        game.tick({});
    }
    check(posted==63 && looping>=55,"Death timing or persistent pose changed");
    std::printf("death_tick=%u corpse_ticks=%u actor_events=%u\n",posted,looping,p.actorEvents);
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==2,"Expected a private new-game directory with reaction clips");
    exercise(argv[1]);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
