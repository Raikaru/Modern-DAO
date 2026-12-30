#include "creation_input.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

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

void exercise(const char *root,unsigned branch,unsigned expected)
{
    Display display;
    Session game(Files::read(root,8u<<20));
    createThroughMenus(game,display,creation::female,creation::rogue);
    check(game.finish(display),"Cannot enter the origin area");

    // The fourth choice can leave one or three hunters dead. Enter
    // through the real menu without writing any plot, actor or order.
    unsigned choices=0;
    answerOpening(game,[&] {
        if (!game.activePanel().showingText() && ++choices==4)
            for (unsigned row=0;row<branch;++row) game.press(ui::Panel::Key::down);
    });
    check(choices==5,"Unexpected opening dialogue");
    const auto &scene=game.scene();
    constexpr unsigned reaction=250,corpse=3;
    std::vector<unsigned> slots,owners;
    for (unsigned i=0;i<scene.pack().population.count;++i) {
        if (!scene.animationActive(MotionActor::resident(i),reaction)) continue;
        slots.push_back(i);
        if (expected>1) {
            // The group branch moves and rotates each hunter before the
            // reaction. Compare with the original converted placement.
            const auto &spawn=scene.pack().population.residents[i].actor;
            const auto feet=scene.residentFeet(i);
            const auto yaw=scene.residentYaw(i);
            check(feet && std::hypot(feet->x-spawn.spawn[0],feet->y-spawn.spawn[1])>1.f,
                  "Hunter remained at initial placement");
            check(yaw && std::cos(*yaw-spawn.yaw)<.999f,"Missing scripted hunter turn");
        }
    }
    for (const auto &[id,queue] : game.actorOrders().actors)
        if (queue.action && queue.action->playing==int(reaction)) owners.push_back(id);
    check(slots.size()==expected && owners.size()==expected,"Missing scripted death");

    const auto &p=game.stats();
    unsigned looping=0,posted=0,events=0,applications=0;
    Frame frame;
    for (unsigned tick=0;tick<120;++tick) {
        if (p.eventErrors || p.triggerErrors || p.ordersDeferred || p.pendingReceivers)
            throw std::runtime_error("Scripted death failed  "+game.lastError());
        check(!game.busy() && !game.paused(),"Death interrupted play");
        unsigned sent=0;
        for (const auto owner : owners) {
            const auto &action=game.actorOrders().actors.at(owner).action;
            check(action && !action->suspended && action->subactions.size()==1,"Lost death action");
            const auto &step=action->subactions.front();
            check(step.durationMs==2100,"Unexpected death timing");
            const bool fired=step.flags.size()>1 && step.flags[1];
            check(fired==(step.elapsedMs>=step.durationMs),"Early or missing death event");
            if (fired) ++sent;
        }
        if (sent && !posted) {
            check(sent==expected && game.pendingEvents()>=expected,"Death callback was not queued");
            posted=tick;
            events=p.actorEvents;
            applications=p.effectApplications;
        } else if (posted && tick==posted+1) {
            check(p.actorEvents>=events+expected,"Death callback did not reach each actor");
            check(p.effectApplications>=applications+expected,"Missing death visual requests");
        }
        unsigned poses=0;
        for (const auto slot : slots) {
            const auto actor=MotionActor::resident(slot);
            check(scene.controllerReleased(actor)==bool(posted),
                  "Hunter obstacle was removed before death or remained after the callback");
            if (scene.animationActive(actor,corpse)) ++poses;
            else check(!looping && scene.animationActive(actor,reaction),"Missing or interrupted corpse pose");
        }
        check(!poses || poses==expected,"Reactions diverged");
        if (poses) ++looping;
        // Reading interpolated render state cannot advance the command.
        if (tick>=60 && tick<=66) {
            game.prepare(frame,960,544,.5f);
            game.prepare(frame,960,544,1.f);
        }
        game.tick({});
    }
    check(posted==63 && looping>=55,"Death timing or persistent pose changed");
    std::printf("hunters=%u death_tick=%u corpse_ticks=%u actor_events=%u\n",
                expected,posted,looping,p.actorEvents);
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==2,"Expected a private new-game directory with reaction clips");
    exercise(argv[1],1,1);
    exercise(argv[1],2,3);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
