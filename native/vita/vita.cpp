#include "vita.h"
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace device {
namespace {
constexpr int width = 960, height = 544;
using Pixel = std::uint32_t;
constexpr Pixel page = 0xff201913, stripe = 0xff30261c, text = 0xfffcf7ed;
constexpr Pixel muted = 0xffc8b29a, green = 0xffb3ec68, red = 0xff787aff;
Pixel *frame = nullptr;

// Small bitmap alphabet for a single offline results screen. No fonts,
// image assets or graphics libraries are required.
constexpr char symbols[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:/. -";
constexpr unsigned char glyphs[][7] = {
    {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {15,16,16,16,16,16,15},
    {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
    {15,16,16,19,17,17,15}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14},
    {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,25,25,21,19,19,17}, {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31}, {14,17,19,21,25,17,14},
    {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31}, {30,1,1,14,1,1,30},
    {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30}, {14,16,16,30,17,17,14},
    {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14}, {14,17,17,15,1,1,14},
    {0,4,4,0,4,4,0}, {1,1,2,4,8,16,16}, {0,0,0,0,0,6,6}, {}, {0,0,0,31,0,0,0}
};
static_assert(sizeof(glyphs) / sizeof(glyphs[0]) == sizeof(symbols)-1);

void bar(int x, int y, int w, int h, Pixel color)
{
    for (int r = 0; r < h; ++r) std::fill_n(frame + (y+r)*width + x, w, color);
}

void label(int x, int y, const char *s, Pixel color, int scale = 3)
{
    for (; *s && x+scale*5 <= width; ++s, x += scale*6) {
        char c = *s;
        if (c >= 'a' && c <= 'z') c -= 'a'-'A';
        const char *symbol = std::strchr(symbols, c);
        if (!symbol) continue;
        const auto &glyph = glyphs[symbol-symbols];
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (glyph[row] & (16 >> col)) bar(x+col*scale, y+row*scale, scale, scale, color);
    }
}
} // namespace

std::uint64_t micros() { return sceKernelGetProcessTimeWide(); }

void start()
{
    // Existing directories are fine. fopen, fflush and fclose determine
    // whether the results were actually saved.
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/dao-physics", 0777);
    constexpr unsigned bytes = 2*1024*1024;
    static_assert(width * height * sizeof(Pixel) <= bytes);
    const int block = sceKernelAllocMemBlock("dao-physics", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes, nullptr);
    void *base = nullptr;
    if (block < 0 || sceKernelGetMemBlockBase(block, &base) < 0) return;
    frame = static_cast<Pixel *>(base);
    bar(0, 0, width, height, page);
    bar(40, 30, 8, 38, green);
    label(66, 33, "DAO PHYSICS", text, 5);
    label(652, 41, "RUNNING", muted);
    label(66, 101, "WORKLOAD", muted, 2);
    label(315, 101, "PASS 1 / US", muted, 2);
    label(520, 101, "PASS 2 / US", muted, 2);
    label(725, 101, "PASS 3 / US", muted, 2);
    for (unsigned i = 0; i < 6; i += 2) bar(40, 128+i*48, 880, 48, stripe);
    SceDisplayFrameBuf fb{};
    fb.size = sizeof(fb);
    fb.base = frame;
    fb.pitch = width;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    fb.width = width;
    fb.height = height;
    if (sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0) frame = nullptr;
}

void row(unsigned pass, unsigned index, const char *name, bool ok, std::uint64_t elapsed)
{
    if (!frame || index >= 6 || pass < 1 || pass > 3) return;
    sceDisplayWaitVblankStart();
    const int y = 141+index*48;
    if (pass == 1) label(66, y, name, text);
    char duration[24];
    std::snprintf(duration, sizeof(duration), "%llu", static_cast<unsigned long long>(elapsed));
    label(315 + (pass-1)*205, y, ok ? duration : "FAIL", ok ? green : red);
}

bool publish(const char *temporary)
{
    // Some filesystems reject replacing an existing name. Keep the
    // previous complete file until its replacement is securely closed.
    if (sceIoRename(temporary, results) >= 0) return true;
    constexpr const char *previous = "ux0:data/dao-physics/results.prev";
    sceIoRemove(previous);
    if (sceIoRename(results, previous) < 0) return false;
    if (sceIoRename(temporary, results) < 0) {
        sceIoRename(previous, results);
        return false;
    }
    sceIoRemove(previous);
    return true;
}

bool finish(bool pass, bool saved)
{
    if (!frame) return false;
    sceDisplayWaitVblankStart();
    bar(650, 33, 270, 40, page);
    label(652, 41, pass ? "ALL PASSED" : "CHECK FAILED", pass ? green : red);
    label(44, 445, saved ? results : "COULD NOT SAVE RESULTS.CSV", saved ? muted : red, 2);
#ifdef DAO_VITA_LINK
    label(44, 489, "TRIANGLE TO LINK     CROSS TO EXIT", text);
#else
    label(44, 489, "PRESS CROSS TO EXIT", text);
#endif
    // Require a fresh press so the button used to launch cannot dismiss
    // a short run. The OS reclaims the scanout buffer on process exit.
    bool released = false;
    for (;;) {
        SceCtrlData pad{};
        if (sceCtrlPeekBufferPositive(0, &pad, 1) > 0) {
#ifdef DAO_VITA_LINK
            if (!(pad.buttons & (SCE_CTRL_CROSS | SCE_CTRL_TRIANGLE))) released = true;
            else if (released) return !(pad.buttons & SCE_CTRL_CROSS);
#else
            if (!(pad.buttons & SCE_CTRL_CROSS)) released = true;
            else if (released) return false;
#endif
        }
        sceDisplayWaitVblankStart();
    }
}

#ifdef DAO_VITA_LINK
bool exitPressed()
{
    SceCtrlData pad{};
    return sceCtrlPeekBufferPositive(0, &pad, 1) > 0 && (pad.buttons & SCE_CTRL_CROSS);
}

void listening(const char *address, unsigned port)
{
    char endpoint[64];
    std::snprintf(endpoint, sizeof(endpoint), "LAN %s:%u", address, port);
    bar(40, 430, 890, 100, page);
    label(44, 445, endpoint, text);
    label(44, 489, "LINK OPEN FOR UP TO 2 HOURS    CROSS TO EXIT", muted, 2);
    bar(650, 33, 270, 40, page);
    label(652, 41, "LINK READY", green);
}

void job(const char *name)
{
    bar(650, 33, 270, 40, page);
    label(652, 41, name, text);
    bar(40, 128, 880, 6*48, page);
    for (unsigned i = 0; i < 6; i += 2) bar(40, 128+i*48, 880, 48, stripe);
    bar(545, 430, 385, 50, page);
}

void ready(bool pass, bool sent, bool saved)
{
    bar(650, 33, 270, 40, page);
    label(652, 41, pass ? "LINK READY" : "CHECK FAILED", pass ? green : red);
    label(550, 445, !sent ? "SEND FAILED" : saved ? "SENT" : "SENT / SAVE FAILED", sent && saved ? green : red);
}

void stopped(const char *reason)
{
    bar(650, 33, 270, 40, page);
    label(652, 41, "LINK CLOSED", muted);
    bar(40, 430, 890, 100, page);
    label(44, 445, reason, text);
    label(44, 489, "PRESS CROSS TO EXIT", text);
    while (!exitPressed()) sceDisplayWaitVblankStart();
}
#endif
} // namespace device
