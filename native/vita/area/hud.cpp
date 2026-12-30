#include "hud.h"
#include "../font.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace dao::vita {
namespace {
using Color = std::uint32_t;
constexpr Color ink = 0xda1c1711, linen = 0xffe2f1fa, gold = 0xff78bcdf, mint = 0xffb7dca4;

class Canvas {
public:
    explicit Canvas(Frame &f) : out(f.ui) { out.clear(); out.reserve(4096); }

    void box(int x, int y, int w, int h, Color c)
    {
        if (w < 1 || h < 1 || x < 0 || y < 0 || x+w > 960 || y+h > 544 || out.size() >= 4096)
            return;
        using U = std::uint16_t;
        out.push_back({U(x), U(y), U(w), U(h), c});
    }

    void diamond(int x, int y, int radius, Color c)
    {
        for (int row = -radius; row <= radius; ++row) {
            const int width = radius - std::abs(row);
            box(x-width, y+row, 2*width+1, 1, c);
        }
    }

    void text(int x, int y, const char *s, Color c = linen, int scale = 2)
    {
        using namespace device::font;
        for (; *s && x + 5*scale <= 960; ++s, x += scale*6) {
            char ch = *s;
            if (ch >= 'a' && ch <= 'z') ch -= 'a'-'A';
            const auto *symbol = std::strchr(symbols, ch);
            if (!symbol) continue;
            const auto &bitmap = glyphs[symbol-symbols];
            for (int row = 0; row < 7; ++row) {
                for (int bit = 0; bit < 5;) {
                    const int start = bit;
                    while (bit < 5 && (bitmap[row] & (16 >> bit))) ++bit;
                    if (bit != start)
                        box(x+scale*start, y+scale*row, (bit-start)*scale, scale, c);
                    ++bit;
                }
            }
        }
    }

    void center(int y, const char *s, Color c, int scale = 2)
    {
        text(std::max(12,481-3*scale*int(std::strlen(s))), y, s, c, scale);
    }

    void line(int y, const char *s)
    {
        const int len = std::min(926, 12*int(std::strlen(s)) + 36);
        box(480-len/2, y-10, len, 34, ink);
        center(y,s,linen);
    }

private:
    std::vector<Rect> &out;
};

const char *compass(float radians)
{
    constexpr const char *directions[] = {"N","NE","E","SE","S","SW","W","NW"};
    return directions[(8 + int(std::round(radians * (4.f / 3.14159265f)))) % 8];
}
} // namespace

void drawHud(Frame &frame, const Scene &scene, const Overlay &data)
{
    Canvas ui(frame);
    if (data.mode == Overlay::Mode::hidden && !data.run) return;
    const char *title = scene.pack().title();
    const int len = int(std::strlen(title))*12;
    ui.box(20,18,len+98,36,ink);
    ui.box(20,18,3,36,gold);
    ui.diamond(41,35,9,gold);
    ui.diamond(41,35,5,ink);
    ui.text(61,29,title);
    ui.box(72+len,27,1,18,gold);
    ui.text(85+len,29,compass(scene.heading()),gold);
    char buf[96];
    if (data.fps > 0) {
        std::snprintf(buf,sizeof(buf),"%.1f FPS",double(data.fps));
        ui.box(812,18,128,36,ink);
        ui.text(826,29,buf,data.fps >= data.targetHz - .5f ? mint : gold);
    }
    if (data.run) {
        ui.line(500,data.run);
        return;
    }
    if (*scene.message()) ui.line(450,scene.message());

    if (data.mode == Overlay::Mode::controls) {
        if (scene.hasCompanion()) {
            ui.box(20,292,324,26,ink);
            ui.text(36,299,scene.companion().waiting() ? "L + CROSS    FOLLOW" : "L + CROSS    WAIT HERE",mint);
        }
        ui.box(20,318,324,161,ink);
        ui.box(20,318,324,2,gold);
        ui.text(36,336,"L STICK   WALK");
        ui.text(36,359,"R STICK   LOOK");
        ui.text(36,382,"L / R     ZOOM");
        if (scene.pack().campaignArea.empty()) {
            ui.text(36,405,"D-PAD     RESOLUTION");
            ui.text(36,428,"START     RETURN");
            ui.text(36,451,"SELECT    CHANGE AREA");
            ui.line(500,"CROSS  INSPECT     SQUARE  STATS     TRIANGLE  LINK");
        } else {
            ui.text(36,405,"LEFT/RIGHT   RESOLUTION");
            ui.text(36,428,"START     PAUSE AND SAVE");
            ui.text(36,451,"SELECT    EXPLORER");
            ui.line(500,"CROSS  USE     R + CROSS  ATTACK     SQUARE  STATS     TRIANGLE  LINK");
        }
    } else if (data.mode == Overlay::Mode::timings) {
        const auto &s = scene.stats();
        ui.box(20,67,359,data.cache.poolBytes ? 168 : 121,ink);
        std::snprintf(buf,sizeof(buf),"%u X %u   %u TRIANGLES",data.width,data.height,s.triangles);
        ui.text(34,80,buf,gold);
        std::snprintf(buf,sizeof(buf),"%u VISIBLE   %u CULLED",s.visible,s.culled);
        ui.text(34,103,buf);
        std::snprintf(buf,sizeof(buf),"FRAME %5.1f  TICK %5.1f MS",double(data.frameMs),double(data.tickMs));
        ui.text(34,126,buf);
        std::snprintf(buf,sizeof(buf),"WAIT %5.1f MS   %.1f M",double(data.waitMs),double(s.travelled));
        ui.text(34,149,buf);
        if (data.cache.poolBytes) {
            const auto &c = data.cache;
            std::snprintf(buf,sizeof(buf),"FULL MIPS %u / %u   IO %u",c.full,c.visible,c.pending);
            ui.text(34,172,buf);
            std::snprintf(buf,sizeof(buf),"POOL %.1f MB   ERRORS %u",
                          double(c.poolBytes)/1048576.,unsigned(c.errors));
            ui.text(34,195,buf,c.errors ? gold : mint);
        }
        ui.line(500,data.targetHz == 60 ? "L + SQUARE  SWITCH TO 30 HZ     SQUARE  HIDE DISPLAY" :
                                         "L + SQUARE  SWITCH TO 60 HZ     SQUARE  HIDE DISPLAY");
    }
}

void drawCharacterPreview(Frame &frame,unsigned index,unsigned count)
{
    Canvas ui(frame);
    char label[64];
    std::snprintf(label,sizeof(label),"APPEARANCE   %u / %u",index,count);
    ui.box(22,20,304,40,ink);
    ui.diamond(42,39,6,gold);
    ui.text(60,32,label);
    ui.box(22,477,916,48,ink);
    ui.text(40,494,"UP DOWN   BROWSE",gold);
    ui.text(290,494,"R STICK   LOOK");
    ui.text(530,494,"X   SELECT",mint);
    ui.text(746,494,"CIRCLE   BACK");
}

void drawPage(Frame &frame, const char *title, const char *detail,
              const char *hint, const char *footer, int progress)
{
    frame.clear = 0xff1b1510;
    frame.batches.clear();
    Canvas ui(frame);
    ui.box(122,125,716,1,0xff486476);
    ui.diamond(480,125,13,gold);
    ui.diamond(480,125,9,ink);
    ui.diamond(480,125,4,gold);
    ui.center(67,"D A O   /   T R A I L",gold);
    ui.center(188,title,linen,3);
    ui.center(245,detail,mint);
    if (progress >= 0) {
        ui.box(255,289,450,4,0xff423b33);
        ui.box(255,289,450*std::clamp(progress,0,100)/100,4,gold);
    }
    ui.center(339,hint,linen);
    ui.box(122,420,716,1,0xff486476);
    ui.center(464,footer,gold);
}
} // namespace dao::vita
