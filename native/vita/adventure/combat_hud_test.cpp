#include "combat_hud.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::adventure;

void check(bool pass, const char *message)
{
    if (!pass) throw std::runtime_error(message);
}

std::vector<Rect> render(const CombatHud &state, unsigned existing = 1)
{
    Frame frame;
    frame.batches.resize(1);
    frame.batches[0].mesh = 42;
    frame.ui.reserve(4096);
    frame.ui.resize(existing,{1,2,3,4,5});
    const auto *before = frame.ui.data();
    drawCombatHud(frame,state);
    check(frame.batches.size()==1 && frame.batches[0].mesh==42 &&
          frame.ui.data()==before && frame.ui.size()<=4096 && frame.ui.size()>=existing,
          "HUD changed world or exceeded the native UI budget");
    for (unsigned i=0; i<existing; ++i) check(frame.ui[i].rgba==5,"Replaced existing HUD");
    for (unsigned i=existing; i<frame.ui.size(); ++i) {
        const auto &r = frame.ui[i];
        check(r.w && r.h && r.x+r.w<=960 && r.y>=66 && r.y+r.h<=544,
              "Combat HUD overlaps compass or screen edge");
    }
    return frame.ui;
}

bool rect(const std::vector<Rect> &ui, unsigned x, unsigned y, unsigned width, unsigned height)
{
    return std::any_of(ui.begin(),ui.end(),[&](Rect r) {
        return r.x==x && r.y==y && r.w==width && r.h==height;
    });
}
} // namespace

int main() try
{
    CombatHud state;
    check(render(state).size()==1,"Empty HUD drew a panel");
    state.count = 1;
    state.party[0] = {"Hero",50,100,15,60,true};
    state.target = CombatantHud{"Enemy",3,4};
    state.distance = 10.25f;
    const auto first = render(state);
    check(rect(first,64,96,47,10) && rect(first,64,116,24,10) && rect(first,348,98,180,10),
          "Health, stamina or target reading incorrect");
    state.party[0].health = .1f;
    state.party[0].stamina = -1;
    state.target->health = 10000;
    const auto low = render(state);
    check(rect(low,64,96,1,10) && !rect(low,64,116,1,10) && rect(low,348,98,240,10),
          "Missing last health point or meter overflow");

    state.party[0].maxHealth = NAN;
    state.party[0].maxStamina = 0;
    state.target->health = INFINITY;
    state.distance = NAN;
    const auto missing = render(state);
    check(!rect(missing,64,96,94,10) && !rect(missing,348,98,240,10),
          "Unavailable reading presented as a meter");

    state.party.fill({std::string(128,'8'),9999,9999,9999,9999,true});
    state.party[1].name = "Guérisseur";
    state.target = state.party[0];
    state.distance = 123.f;
    state.count = ~0u;
    const auto full = render(state);
    check(rect(full,20,294,206,70) && full.size()<1400,
          "Fourth member missing or unexpected rectangle cost");
    check(render(state,4095).size()==4095,"Partial card with exhausted UI stream");
    Frame prompt;
    drawInteractionHud(prompt,{});
    check(prompt.ui.empty(),"Empty interaction drew a panel");
    drawInteractionHud(prompt,"Talk to Éla");
    check(rect(prompt.ui,362,490,236,34),"Interaction label was not centered on display cells");
    prompt.ui.clear();
    drawInteractionHud(prompt,std::string(500,'W'));
    check(rect(prompt.ui,176,490,608,34),"Long interaction label was not clipped");
    for (const auto &r : prompt.ui)
        check(r.x>=176 && r.x+r.w<=784 && r.y>=490 && r.y+r.h<=524,"Interaction bounds");
    prompt.ui.resize(4095);
    drawInteractionHud(prompt,"Open");
    check(prompt.ui.size()==4095,"Partial prompt with exhausted UI stream");
    std::puts("Combat HUD checks passed");
} catch (const std::exception &error) {
    std::fprintf(stderr,"%s\n",error.what());
    return 1;
}
