#include "creation_input.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;

void check(bool ok,const char *message)
{
    if (!ok) throw std::runtime_error(message);
}
struct Display final : Renderer {
    unsigned uploads=0,frames=0;
    void upload(const Upload &u) override {
        check(u.vertices && u.header.vertices && u.header.instances,"No model upload");
        ++uploads;
    }
    void resize(unsigned,unsigned) override {}
    dao::gfx::Usage usage() const override { return {}; }
    dao::gfx::Timing render(const Frame &f,dao::gfx::Image * = nullptr) override {
        check(f.ui.size()<4096,"Panel overflow");
        for (auto r : f.ui)
            check(r.x+r.w<=960 && r.y+r.h<=544 && r.w && r.h,"Panel bounds");
        ++frames;
        return {};
    }
};

void exercise(const std::string &root,int g,int c)
{
    Display screen;
    auto files=Files::read(root,8u<<20);
    check(files.templates && !files.saved && !files.effects,"Unexpected saved game");
    const bool storyItems=!files.rules.itemTemplates.empty();
    const auto rules=creation::load(*files.tables,files.templates->creation());
    auto expected=creation::autofill(rules,creation::defaults(rules,g,c));
    auto view=creation::preview(rules,expected);
    Session game(std::move(files));
    check(game.creator() && !game.busy() && game.stats().creationRequests==1,"No script request");
    const auto trace=createThroughMenus(game,screen,g,c);
    check(game.party().party.size()==1 && game.inventory() && game.stats().createdHeroes==1,"No solo hero");
    const auto &actor=game.party().party.front();
    check(!actor.abilities.empty() && !actor.saved.empty() && actor.active && actor.gender==g,
          "No active hero data");
    for (unsigned i=0;i<view.attributes.size();++i) {
        const auto row=std::find_if(actor.saved.begin(),actor.saved.end(),[&](const auto &v) {
            return !unsigned(v.list) && v.id==i+1;
        });
        check(row!=actor.saved.end() && row->base && *row->base==view.attributes[i],"Bad starting attribute");
    }
    check(game.finish(screen) && screen.uploads==2,"Missing origin scene");
    check(game.placedInventory() && game.scene().partySize()==1,"Missing equipment or extra heroes");
    const auto &area=game.area();
    const auto &name=game.party().area;
    check(world::equal(name,area.text(area.objects.front().resource)),"Wrong origin");
    auto pos=game.scene().physics().feet();
    check(actor.position && std::hypot(pos.x-actor.position->at(0),pos.y-actor.position->at(1))<.5f,
          "Away from script arrival");
    Frame frame;
    game.prepare(frame,960,544,1);
    screen.render(frame);
    check(game.scene().stats().playerDraws>0,"Missing new player draws");
    for (unsigned n=0;n<90 && !game.busy() && !game.paused();++n) {
        Input controls;
        controls.forward=.75f;
        game.tick(controls);
    }
    const auto &p=game.stats();
    if (p.eventErrors || p.triggerErrors) throw std::runtime_error("Opening event error  "+game.lastError());
    check(p.areaEnter==1 && p.areaSpecial==1 && p.areaPreExit==1 && p.areaPostExit==0,
          "Wrong opening area lifecycle");
    check(p.conversations==1 && game.conversing() && game.paused() && game.pendingEvents(),
          "No opening conversation holding the last area event");
    game.press(ui::Panel::Key::cancel);
    check(game.conversing() && game.paused() && !p.areaPostExit,"Cancelled a story conversation");
    std::printf("gender=%d class=%d keys=%u previews=%u opening=%u instructions=%u abilities=%zu "
                "items=%zu quickslots=%zu actors=%zu player_draws=%u walking=%.3f dialog=%u pending=%zu\n",
                g,c,trace.presses,trace.previewDraws,p.openingEvents,p.openingInstructions,actor.abilities.size(),
                game.inventory()->items.size(),game.character()->quickslots.size(),
                game.placedInventory()->templateActors.size(),game.scene().stats().playerDraws,
                game.scene().stats().travelled,p.conversations,game.pendingEvents());
    if (!storyItems) return;
    const auto initial=game.inventory()->items.size();
    const auto opening=answerOpening(game,[&] {
        game.prepare(frame,960,544,1);
        game.overlay(frame);
        check(!frame.ui.empty(),"No visible dialogue");
        screen.render(frame);
    });
    check(opening.items>initial && opening.choices==5 && p.lines>p.silentCuts &&
          p.actorEvents && p.areaPostExit==1,
          "Opening quest item, choices or event delivery missing");
    // Upon resuming, actors can see one another for the first time.
    // Each perception event enters the queue for exactly the next tick.
    // Older content has no perception metadata and should be idle already.
    const auto visible=p.appearances;
    check(game.pendingEvents()==visible,"Unexpected signals after the opening");
    if (visible) {
        const auto before=p.actorEvents;
        game.tick({});
        check(p.actorEvents==before+visible && !game.pendingEvents() &&
              !p.eventErrors && !p.pendingReceivers,"Opening perception events were lost");
    }
    Input step;
    step.forward=.75f;
    for (unsigned i=0;i<15;++i) game.tick(step);
    check(game.scene().stats().travelled>0 && p.triggerEntries && !p.eventErrors && !p.triggerErrors,
          "Movement after dialogue failed");
}
} // namespace

int main(int argc,char **argv) try
{
    check(argc==2,"Expected a private new-game campaign directory");
    for (int g : {creation::male,creation::female})
        for (int c : {creation::warrior,creation::rogue}) exercise(argv[1],g,c);
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
