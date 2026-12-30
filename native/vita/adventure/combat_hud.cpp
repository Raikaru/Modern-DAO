#include "combat_hud.h"
#include "../area/ui/bitmap_font.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dao::vita::adventure {
namespace {
using Color = std::uint32_t;
constexpr Color ink = 0xe41c1711, linen = 0xffe2f1fa, gold = 0xff78bcdf, muted = 0xffb7baba;
constexpr Color blood = 0xff565adb, stamina = 0xff60baed, warning = 0xff8c96ff;
constexpr Color empty = 0xff41362e, edge = 0xff62584a;
constexpr unsigned top = 66; // Below the area name and compass

bool available(float value, float maximum)
{
    return std::isfinite(value) && std::isfinite(maximum) && maximum>0;
}

struct Canvas {
    std::vector<Rect> &out;

    // Each card has at most 18 name cells, 6 distance cells and two
    // six-cell readings. Each bitmap cell takes at most nine rectangles.
    // Budget a further 28 for marks and meters. Never cut a card in half.
    bool fits() const { return out.size()<=4096-352; }

    void box(unsigned x, unsigned y, unsigned w, unsigned h, Color c)
    {
        using U = std::uint16_t;
        out.push_back({U(x),U(y),U(w),U(h),c});
    }

    void name(unsigned x, unsigned y, std::string_view value, Color color, unsigned width)
    {
        // Normal ASCII names use no temporary string. Apply the panel's
        // accent folding before counting characters for a longer label.
        value = value.substr(0,4*(width+1));
        if (std::any_of(value.begin(),value.end(),[](unsigned char c) { return c<32 || c>126; }))
            ui::bitmap::text(*this,x,y,ui::bitmap::display(value),color,width);
        else ui::bitmap::text(*this,x,y,value,color,width);
    }

    void right(unsigned x, unsigned y, std::string_view value, Color color)
    {
        ui::bitmap::text(*this,x-12*unsigned(value.size()),y,value,color,6);
    }

    void meter(unsigned x, unsigned y, unsigned width, std::string_view label,
               float value, float maximum, Color color)
    {
        ui::bitmap::text(*this,x,y,label,linen,2);
        const unsigned start = x+32, span = width-88;
        const float ratio = std::clamp(value/maximum,0.f,1.f);
        box(start,y+2,span,10,empty);
        if (ratio>0) box(start,y+2,std::max(1u,unsigned(ratio*span+.5f)),10,color);
        for (unsigned i=1; i<4; ++i) box(start+i*span/4,y+2,1,10,ink);
        // A positive fraction must not display as zero while still alive.
        if (value>9999) right(x+width,y,"999+",linen);
        else {
            char digits[5];
            std::snprintf(digits,sizeof(digits),"%u",unsigned(std::ceil(std::max(0.f,value))));
            right(x+width,y,digits,value<=0 ? muted : linen);
        }
    }

    unsigned party(unsigned y, const CombatantHud &actor)
    {
        constexpr unsigned x = 20, w = 206;
        const bool hp = available(actor.health,actor.maxHealth);
        const bool st = available(actor.stamina,actor.maxStamina);
        const unsigned h = 30+20*unsigned(hp)+20*unsigned(st);
        box(x,y,w,h,ink);
        box(x,y,3,h,actor.controlled ? gold : edge);
        if (actor.controlled) {
            for (unsigned i=0; i<7; ++i)
                box(x+11,y+8+2*i,2+2*std::min(i,6-i),2,gold);
        }
        name(x+24,y+8,actor.name,actor.controlled ? gold : linen,14);
        unsigned row = y+28;
        if (hp) {
            meter(x+12,row,w-24,"HP",actor.health,actor.maxHealth,
                  actor.health<=actor.maxHealth*.25f ? warning : blood);
            row += 20;
        }
        if (st) meter(x+12,row,w-24,"ST",actor.stamina,actor.maxStamina,stamina);
        return y+h+6;
    }

    void target(const CombatantHud &actor, float distance)
    {
        constexpr unsigned w = 352, x = (960-w)/2;
        const bool hp = available(actor.health,actor.maxHealth);
        box(x,top,w,hp ? 52 : 32,ink);
        box(x,top,w,2,blood);
        // A crosshair distinguishes the current target from party members.
        box(x+12,top+15,16,2,warning);
        box(x+19,top+8,2,16,warning);
        name(x+38,top+9,actor.name,linen,18);
        if (std::isfinite(distance) && distance>=0) {
            const auto tenths = unsigned(std::min(999.f,distance*10+.5f));
            char metres[16];
            if (distance>=100) right(x+w-12,top+9,"100+ M",gold);
            else {
                std::snprintf(metres,sizeof(metres),"%u.%u M",tenths/10,tenths%10);
                right(x+w-12,top+9,metres,gold);
            }
        }
        if (hp) meter(x+12,top+30,w-24,"HP",actor.health,actor.maxHealth,blood);
    }
};
} // namespace

void drawInteractionHud(Frame &frame, std::string_view hint)
{
    // Reserve the bottom line for the current action. A message from the
    // game or a held modifier takes precedence at the call site.
    constexpr unsigned columns=42, y=490, h=34;
    if (hint.empty() || frame.ui.size()>4096-(columns+5)*9-4) return;
    const auto name=ui::bitmap::display(hint.substr(0,4*(columns+1)));
    const unsigned width=104+12*std::min(unsigned(name.size()),columns);
    const unsigned x=(960-width)/2;
    Canvas canvas{frame.ui};
    canvas.box(x,y,width,h,ink);
    canvas.box(x,y,3,h,gold);
    canvas.box(x+78,y+8,1,18,edge);
    ui::bitmap::text(canvas,x+11,y+10,"CROSS",gold,5);
    ui::bitmap::text(canvas,x+92,y+10,name,linen,columns);
}

void drawCombatHud(Frame &frame, const CombatHud &state)
{
    Canvas canvas{frame.ui};
    if (state.target && canvas.fits()) canvas.target(*state.target,state.distance);
    unsigned y = top;
    for (unsigned i=0; i<state.count && i<state.party.size() && canvas.fits(); ++i)
        y = canvas.party(y,state.party[i]);
}
} // namespace dao::vita::adventure
