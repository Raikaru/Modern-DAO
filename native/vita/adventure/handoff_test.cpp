#include "creation_input.h"
#include "handoff_recording.h"
#include "play.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;
constexpr auto destination="pre100ar_kings_camp";

void check(bool ok,const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

struct Display final : Renderer {
    void upload(const Upload &data) override
    {
        check(data.vertices && data.header.instances,"Empty scene upload");
    }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &,dao::gfx::Image *) override { return {}; }
};

void healthy(const Session &game)
{
    const auto &p=game.stats();
    if (p.eventErrors || p.triggerErrors || p.ordersDeferred || p.pendingReceivers || p.refused)
        throw std::runtime_error("Unresolved campaign event. "+game.lastError());
}

bool carriesArtifacts(const Session &game)
{
    const auto *bag=game.inventory();
    check(bag,"Missing hero inventory");
    return std::any_of(bag->items.begin(),bag->items.end(),[](const auto &entry) {
        return world::equal(entry.second.resource,"bed100im_elven_artifacts") ||
               world::equal(entry.second.resource,"bed100im_elven_artifacts.uti");
    });
}

struct Handoff {
    unsigned marker=world::unknown,arrival{},postExits{},storyCount{},storyId{};
    bool hadArtifacts{},cailan{},duncan{};

    explicit Handoff(const Files &files)
    {
        for (const auto &map : files.definition.maps)
            if (world::equal(map.tag,"wide_open_world"))
                for (unsigned i=0;i<map.pins.size();++i)
                    if (world::equal(map.pins[i].tag,"wmlf_ostagar")) marker=i;
        check(marker!=world::unknown,"Campaign has no Ostagar marker");
    }

    void checkParty(const Session &game) const
    {
        check(game.party().party.size()==1 && game.controlled()==game.leaderId() &&
              game.scene().partySize()==1,"Origin companion travelled with the hero");
        check(!carriesArtifacts(game),"Farewell failed to remove the elven artifacts");
        check(storyCount && game.story().size()>=storyCount && game.story()[storyCount-1].id==storyId,
              "Missing departure story event");
        const auto &map=game.travel();
        check(map.maps.count(map.primary),"Missing primary world map");
        const auto &pins=map.maps.at(map.primary).pins;
        check(marker<pins.size() && map.locations.at(pins[marker]).state>0,
              "Ostagar world map marker unavailable");
    }

    void loaded(const Session &game,unsigned ticks)
    {
        if (game.scene().pack().campaignArea!=destination) return;
        check(!arrival && ticks && hadArtifacts,"Expected the Dalish farewell before Ostagar");
        arrival=ticks;
        postExits=game.stats().areaPostExit;
        storyCount=unsigned(game.story().size());
        if (storyCount) storyId=game.story().back().id;
        const auto *entry=game.area().arrival({destination,"prelude_start"});
        check(entry,"Missing or ambiguous arrival waypoint");
        const auto p=game.scene().physics().feet();
        check(std::hypot(p.x-entry->feet.x,p.y-entry->feet.y)<.1f,"Wrong Ostagar entry");
        checkParty(game);
    }

    void observe(const Session &game)
    {
        if (!arrival) {
            if (!hadArtifacts) hadArtifacts=carriesArtifacts(game);
            return;
        }
        if (!game.conversing()) return;
        const auto *actors=game.placedInventory();
        check(actors,"Missing local Ostagar actors");
        const auto owner=actors->templateActors.find(game.conversationOwner());
        if (owner==actors->templateActors.end()) return;
        if (world::equal(owner->second.tag,"pre100cr_cailan")) cailan=true;
        if (cailan && world::equal(owner->second.tag,"pre100cr_duncan")) duncan=true;
    }
};

void drive(Play &play,Display &screen,Handoff &test)
{
    auto &game=play.game();
    createThroughMenus(game,screen,creation::female,creation::rogue);
    check(play.finish(screen),"Could not start the Dalish origin");
    unsigned ticks=0;
    for (const auto &input : route::recording) {
        for (unsigned n=0;n<input.count;++n) {
            if (input.input<2) {
                check(!game.paused(),"Recording expected gameplay during a menu");
                Input controls;
                controls.right=input.right/1000.f;
                controls.forward=input.forward/1000.f;
                controls.inspect=input.input==1;
                play.tick(controls);
                ++ticks;
            } else if (input.input==8) play.pause();
            else if (input.input==9) check(play.quickAttack(),"Recorded attack failed");
            else check(game.paused() && play.press(Play::Key(input.input-2))==Play::Action::none,
                       "Recording and campaign menus diverged");
            if (game.busy()) {
                check(play.finish(screen),"Area transition failed");
                test.loaded(game,ticks);
            }
            healthy(game);
            test.observe(game);
        }
    }
    check(ticks==route::ticks && test.arrival && test.cailan && test.duncan &&
          !game.paused() && !game.conversing() && game.stats().areaPostExit>test.postExits,
          "Ostagar opening conversations did not complete");
    test.checkParty(game);
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==3,"Expected a private campaign and an isolated slot directory");
    auto files=Files::read(argv[1],8u<<20);
    Display screen;
    Handoff test(files);
    std::uint32_t digest;
    {
        Play play(std::move(files),argv[2]);
        drive(play,screen,test);
        digest=checkpoint::snapshot(play.game());
        play.save(1);
    }
    Play cold(Files::read(argv[1],8u<<20),argv[2]);
    cold.load(1,screen);
    const auto &restored=cold.game();
    check(checkpoint::snapshot(restored)==digest && restored.scene().pack().campaignArea==destination,
          "Cold restore changed the campaign");
    check(cold.cachedTicks()==test.arrival && cold.lastLoadReplayedTicks()==route::ticks-test.arrival,
          "Cold restore did not use the Ostagar arrival");
    test.checkParty(restored);
    const auto start=restored.scene().physics().feet();
    Input move;
    move.forward=.7f;
    for (unsigned i=0;i<15;++i) cold.tick(move);
    healthy(restored);
    const auto end=restored.scene().physics().feet();
    const auto distance=std::hypot(start.x-end.x,start.y-end.y);
    check(distance>.1f,"Movement failed after loading");
    std::printf("Campaign handoff passed. Arrival %u, total %u, story %u, replayed %u, moved %.3f m.\n",
                test.arrival,route::ticks,test.storyId,cold.lastLoadReplayedTicks(),distance);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
