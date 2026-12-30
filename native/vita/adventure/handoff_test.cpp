#include "creation_input.h"
#include "handoff_recording.h"
#include "play.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;
constexpr auto ostagar="pre100ar_kings_camp";
constexpr auto wilds="pre200ar_korcari_wilds";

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

const campaign::Inventory &inventory(const Session &game)
{
    const auto *bag=game.inventory();
    check(bag,"Missing hero inventory");
    return *bag;
}

bool carriesArtifacts(const Session &game)
{
    const auto &items=inventory(game).items;
    return std::any_of(items.begin(),items.end(),[](const auto &entry) {
        return world::equal(entry.second.resource,"bed100im_elven_artifacts") ||
               world::equal(entry.second.resource,"bed100im_elven_artifacts.uti");
    });
}

void checkEntry(const Session &game,const char *area,const char *waypoint)
{
    const auto *entry=game.area().arrival({area,waypoint});
    check(entry,"Missing or ambiguous arrival waypoint");
    const auto p=game.scene().physics().feet();
    check(std::hypot(p.x-entry->feet.x,p.y-entry->feet.y)<.1f,"Wrong arrival waypoint");
}

struct Recruit {
    unsigned id,set;
    std::vector<campaign::WornItem> worn;
};

struct Handoff {
    unsigned marker=world::unknown,arrival{},postExits{},storyCount{},storyId{};
    bool hadArtifacts{},cailan{},duncan{};
    bool alistair{},guard{};
    unsigned gateTicks{};
    std::vector<Recruit> travelling;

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
        check(game.controlled()==game.leaderId(),"Unexpected player at destination");
        const auto &party=game.party().party;
        if (!gateTicks) {
            check(party.size()==1 && game.scene().partySize()==1,"Origin companion travelled with the hero");
        } else {
            check(party.size()==travelling.size() && game.scene().partySize()==party.size(),
                  "Wrong Wilds roster size");
            for (unsigned i=0;i<party.size();++i) {
                const auto &before=travelling[i];
                check(party[i].id==before.id && party[i].active,"Recruit missing or reordered");
                const auto &items=inventory(game).holders.at(before.id);
                check(items.activeSet==before.set && items.equipped==before.worn,
                      "Equipment changed across the gate");
                for (const auto &item : items.equipped)
                    check(inventory(game).items.count(item.id),"Missing equipped item");
            }
        }
        check(!carriesArtifacts(game),"Farewell failed to remove the elven artifacts");
        check(storyCount && game.story().size()>=storyCount && game.story()[storyCount-1].id==storyId,
              "Missing departure story event");
        const auto &map=game.travel();
        check(map.maps.count(map.primary),"Missing primary world map");
        const auto &pins=map.maps.at(map.primary).pins;
        check(marker<pins.size() && map.locations.at(pins[marker]).state>0,
              "Ostagar world map marker unavailable");
    }

    void departing(const Session &game)
    {
        if (game.scene().pack().campaignArea!=ostagar) return;
        const auto &party=game.party().party;
        // This recording talks to Alistair first, then recruits both soldiers at Duncan's fire.
        constexpr const char *names[]={"player","gen00fl_alistair","pre100cr_daveth","pre100cr_jory"};
        check(duncan && alistair && guard && party.size()==std::size(names) && travelling.empty(),
              "Missing Ostagar recruitment or gate guard conversation");
        for (unsigned i=0;i<party.size();++i) {
            const auto &actor=party[i];
            const auto &items=inventory(game).holders.at(actor.id);
            check(world::equal(actor.tag,names[i]) && actor.active && !items.equipped.empty(),
                  "Unexpected party or equipment at the gate");
            travelling.push_back({actor.id,items.activeSet,items.equipped});
        }
    }

    void loaded(const Session &game,unsigned ticks)
    {
        const auto &area=game.scene().pack().campaignArea;
        if (area==wilds) {
            check(arrival && !gateTicks && !travelling.empty(),"Unexpected Wilds arrival");
            gateTicks=ticks;
            checkEntry(game,wilds,"pre200wp_from_camp");
            checkParty(game);
            return;
        }
        if (area!=ostagar) return;
        check(!arrival && ticks && hadArtifacts,"Expected the Dalish farewell before Ostagar");
        arrival=ticks;
        postExits=game.stats().areaPostExit;
        storyCount=unsigned(game.story().size());
        if (storyCount) storyId=game.story().back().id;
        checkEntry(game,ostagar,"prelude_start");
        checkParty(game);
    }

    void observe(const Session &game)
    {
        if (!arrival) {
            if (!hadArtifacts) hadArtifacts=carriesArtifacts(game);
            return;
        }
        if (gateTicks) return;
        const auto &party=game.party().party;
        if (duncan && party.size()==2 && world::equal(party[1].tag,"gen00fl_alistair")) alistair=true;
        if (!game.conversing()) return;
        const auto *actors=game.placedInventory();
        check(actors,"Missing local Ostagar actors");
        const auto owner=actors->templateActors.find(game.conversationOwner());
        if (owner==actors->templateActors.end()) return;
        if (world::equal(owner->second.tag,"pre100cr_cailan")) cailan=true;
        if (cailan && world::equal(owner->second.tag,"pre100cr_duncan")) duncan=true;
        if (alistair && world::equal(owner->second.tag,"pre100cr_soldier_wilds_gate")) guard=true;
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
                test.departing(game);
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
    check(argc==3 || argc==4,"Expected a private campaign, an isolated slot directory and optional goal");
    const std::string_view goal=argc==4 ? argv[3] : "handoff";
    check(goal=="handoff" || goal=="wilds","Unknown destination");
    const auto destination=goal=="wilds" ? wilds : ostagar;
    auto files=Files::read(argv[1],8u<<20);
    Display screen;
    Handoff test(files);
    std::uint32_t digest;
    {
        Play play(std::move(files),argv[2]);
        drive(play,screen,test);
        check(play.game().scene().pack().campaignArea==destination,"Recording ended in the wrong area");
        digest=checkpoint::snapshot(play.game());
        play.save(1);
    }
    Play cold(Files::read(argv[1],8u<<20),argv[2]);
    cold.load(1,screen);
    const auto &restored=cold.game();
    check(checkpoint::snapshot(restored)==digest && restored.scene().pack().campaignArea==destination,
          "Cold restore changed the campaign");
    const auto entry=test.gateTicks ? test.gateTicks : test.arrival;
    check(cold.cachedTicks()==entry && cold.lastLoadReplayedTicks()==route::ticks-entry,
          "Cold restore did not use the final area arrival");
    test.checkParty(restored);
    const auto start=restored.scene().physics().feet();
    Input move;
    move.forward=.7f;
    for (unsigned i=0;i<15;++i) cold.tick(move);
    healthy(restored);
    const auto end=restored.scene().physics().feet();
    const auto distance=std::hypot(start.x-end.x,start.y-end.y);
    check(distance>.1f,"Movement failed after loading");
    std::printf("Campaign handoff passed. Area %s at %u, total %u, story %u, replayed %u, moved %.3f m.\n",
                destination,entry,route::ticks,test.storyId,cold.lastLoadReplayedTicks(),distance);
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
