#include "panel.h"
#include "bitmap_font.h"

#include <algorithm>
#include <array>
#include <cstdio>

namespace dao::vita::ui {
namespace {
using Color = std::uint32_t;
constexpr Color linen = 0xffe2f1fa, gold = 0xff78bcdf, quiet = 0xffb7baba;
constexpr Color bronze = 0xff4a5f76, blue = 0xfff7c78d, red = 0xff8c96ed;
constexpr Color ink = 0xf9241c15, edge = 0xff38414e;

class Canvas {
    std::vector<Rect> &out;
public:
    explicit Canvas(std::vector<Rect> &overlay) : out(overlay) { out.clear(); }
    void box(unsigned x, unsigned y, unsigned w, unsigned h, Color c)
    {
        using U = std::uint16_t;
        out.push_back({U(x),U(y),U(w),U(h),c});
    }

    void text(unsigned x, unsigned y, std::string_view s, Color c, unsigned columns, unsigned scale = 2)
    {
        bitmap::text(*this,x,y,s,c,columns,scale);
    }

    void marker(unsigned x, unsigned y, Color c)
    {
        for (unsigned i = 0; i < 7; ++i) {
            const unsigned radius = (i < 4 ? i : 6-i)*2;
            box(x-radius,y+i*2,2+2*radius,2,c);
        }
    }

    void controls(std::string_view select, bool scrolling, bool reading)
    {
        if (scrolling) {
            box(156,452,20,6,quiet);
            box(163,445,6,20,quiet);
            text(188,448,reading ? "Scroll" : "Move",linen,6);
            box(294,444,28,22,edge);
            box(328,444,28,22,edge);
            text(303,448,"L",gold,1);
            text(337,448,"R",gold,1);
            text(368,448,"Page",linen,4);
        }
        if (!select.empty()) {
            text(526,444,"X",blue,1,3);
            text(556,448,select,linen,7);
        }
        text(710,444,"O",red,1,3);
        text(740,448,"Back",linen,4);
    }
};
} // namespace

void Panel::paint()
{
    // Up to 24 title cells, 14 for the count and 32 for controls. Allow
    // 64 more rectangles for borders, selection, markers and scrollbar.
    static_assert((textRows*textColumns + 24 + 14 + 32)*9 + 64 <= 4096);
    static_assert((listRows*45 + 52 + 24 + 14 + 32)*9 + 64 <= 4096);
    Canvas ui(overlay);
    ui.box(0,0,960,544,0x700e0a08);
    ui.box(126,57,724,446,0x8c100e0c);
    ui.box(118,48,724,446,bronze);
    ui.box(120,50,720,442,ink);
    ui.box(156,48,210,2,gold);
    ui.marker(154,84,gold);
    ui.text(180,81,heading,linen,24,3);
    ui.box(150,121,658,1,bronze);
    ui.box(150,425,658,1,bronze);
    const bool reading = mode == Mode::text;
    const auto rows = reading ? textRows : listRows;
    const auto count = rowCount();
    const auto end = std::min(first+rows,count);
    if (count && (!reading || count > rows)) {
        char page[72];
        if (reading) std::snprintf(page,sizeof(page),"%zu-%zu / %zu",first+1,end,count);
        else std::snprintf(page,sizeof(page),"%zu / %zu",current+1,count);
        const auto n = std::min<std::size_t>(14,std::string_view(page).size());
        ui.text(802-unsigned(n)*12,85,page,gold,14);
    }
    if (count > rows) {
        const unsigned length = reading ? 254 : 241;
        const auto size = std::max<unsigned>(12,unsigned(length*rows/count));
        const auto offset = unsigned((length-size)*first/(count-rows));
        ui.box(803,135,3,length,edge);
        ui.box(802,135+offset,5,size,gold);
    }
    std::string_view select;
    if (reading) {
        for (auto i = first; i < end; ++i)
            ui.text(174,154+unsigned(i-first)*35,lines[i],linen,textColumns);
        select = end == count ? "Done" : "Next";
    } else if (!items.empty()) {
        for (auto i = first; i < end; ++i) {
            const auto y = 135+unsigned(i-first)*41;
            const auto &item = items[i];
            const bool focus = i == current;
            if (focus) {
                ui.box(150,y,637,36,0xff354353);
                ui.box(150,y,4,36,gold);
                ui.marker(174,y+11,gold);
            }
            ui.text(198,y+11,item.label,item.enabled ? linen : quiet,44);
            if (!item.enabled) ui.text(752,y+11,"-",quiet,1);
        }
        const auto &item = items[current];
        if (item.enabled) select = "Select";
        auto caption = std::string_view(item.detail);
        if (!item.enabled && caption.empty()) caption = "Unavailable";
        ui.text(160,394,caption,item.enabled ? quiet : gold,52);
    } else {
        ui.text(174,154,"No entries available",quiet,30);
    }
    ui.controls(select,reading ? count > rows : count > 1,reading);
}
} // namespace dao::vita::ui
