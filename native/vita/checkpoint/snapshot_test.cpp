#include "snapshot.h"
#include "adventure/creation_input.h"

#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;
using dao::vita::adventure::checkpoint::snapshot;

void check(bool ok,const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

struct Display final : Renderer {
    void upload(const Upload &) override {}
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &,dao::gfx::Image *) override { return {}; }
};

struct Run {
    bool fresh{};
    std::vector<std::uint32_t> stamps;
};

Run exercise(const char *root,bool present)
{
    using Key=ui::Panel::Key;
    Display display;
    Session game(Files::read(root,8u<<20));
    Run result;
    result.fresh=bool(game.creator());
    if (result.fresh)
        createThroughMenus(game,display,creation::male,creation::warrior);
    check(game.busy(),"Expected initial load");
    bool rejected=false;
    try { snapshot(game); }
    catch (const std::logic_error &) { rejected=true; }
    check(rejected,"Checkpoint allowed an uncommitted scene");
    check(game.finish(display),"Initial scene refused");

    auto sample=[&] {
        const auto stamp=snapshot(game);
        if (present) {
            Frame frame;
            for (float alpha : {.5f,1.f}) {
                game.prepare(frame,960,544,alpha);
                game.overlay(frame);
                check(snapshot(game)==stamp,"Rendering changed simulation digest");
            }
        }
        result.stamps.push_back(stamp);
        return stamp;
    };

    const auto initial=sample();
    game.pause();
    if (game.paused() && !game.conversing()) {
        const auto menu=sample();
        check(menu!=initial,"Pause missing from simulation digest");
        game.press(Key::down);
        check(sample()!=menu,"Menu selection missing from simulation digest");
        game.press(Key::up);
        check(sample()==menu,"Equivalent menu selection gave a different digest");
        game.press(Key::cancel);
        check(sample()==initial,"Closing pause did not restore the initial digest");
    }

    // Stop at the first story dialogue. This also covers deliveries due
    // on the same tick and the deferred area event in a fresh campaign.
    for (unsigned step=0;step<48 && !game.paused();++step) {
        Input controls;
        controls.forward=.75f;
        controls.lookX=(step%3)*.125f;
        if (!step) controls.face=.25f;
        game.tick(controls);
        check(!game.busy(),"Unexpected transition during short walk");
        const auto before=result.stamps.back();
        check(sample()!=before,"Simulation tick missing from digest");
    }
    if (result.fresh) {
        check(game.conversing(),"Expected an opening conversation");
        game.press(Key::confirm);
        sample();
    }
    return result;
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==2,"Expected one private campaign directory");
    const auto first=exercise(argv[1],true);
    const auto replay=exercise(argv[1],false);
    check(first.stamps==replay.stamps,"Replay diverged with presentation skipped");
    std::printf("%s campaign, %zu matching simulation checkpoints\n",
                first.fresh ? "New" : "Imported",first.stamps.size());
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
