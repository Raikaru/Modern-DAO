#include "link.h"
#include "app_heap.h"
#include "stream.h"
#include "pace/pace.h"
#include "simd/simd.h"
#include "../vita.h"
#ifdef DAO_AREA_CAMPAIGN
#include "../adventure/controls.h"
#include "../adventure/saves.h"
#include "../adventure/combat_hud.h"
#endif

#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <stdexcept>

extern "C" {
unsigned int _newlib_heap_size_user = dao::vita::appHeapBytes;
// Read by vita-elf-create. The default of 256 KiB overflows while a save loads.
unsigned int sceUserMainThreadStackSize = 2u << 20;
unsigned int _newlib_stack_size = 1u << 20;
}

namespace device {
std::uint64_t micros() { return dao::vita::micros(); }

bool exitPressed()
{
    SceCtrlData pad{};
    return sceCtrlPeekBufferPositive(0,&pad,1) > 0 && (pad.buttons & SCE_CTRL_CIRCLE);
}
} // namespace device

namespace dao::vita {
namespace {
constexpr char storage[] = "ux0:data/dao-area";
constexpr unsigned linkButton = SCE_CTRL_TRIANGLE;
#ifdef DAO_AREA_CAMPAIGN
constexpr adventure::CampaignButtons buttons{
    SCE_CTRL_CIRCLE,SCE_CTRL_CROSS,SCE_CTRL_UP,SCE_CTRL_DOWN,SCE_CTRL_LTRIGGER,
    SCE_CTRL_RTRIGGER,SCE_CTRL_START,SCE_CTRL_SELECT,linkButton
};
#endif

struct Pad {
    SceCtrlData pad{};
    unsigned down = 0, pressed = 0;

    void read()
    {
        if (sceCtrlPeekBufferPositive(0,&pad,1) <= 0 || (pad.buttons & SCE_CTRL_INTERCEPTED)) {
            pad = {};
            pad.lx = pad.ly = pad.rx = pad.ry = 128;
        }
        pressed = pad.buttons & ~down;
        down = pad.buttons;
    }

    static void stick(int x, int y, float &right, float &up)
    {
        const float dx = x-127.5f, dy = 127.5f-y;
        const float radius = std::hypot(dx,dy);
        const float scale = std::clamp((radius-23.f)/104.5f,0.f,1.f)/std::max(1.f,radius);
        right = dx*scale;
        up = dy*scale;
    }

    Input sample(bool party) const
    {
        Input in;
        stick(pad.lx,pad.ly,in.right,in.forward);
        stick(pad.rx,pad.ry,in.lookX,in.lookY);
        in.zoom = float(bool(down & SCE_CTRL_LTRIGGER)) - float(bool(down & SCE_CTRL_RTRIGGER));
        in.order = party && (pressed & SCE_CTRL_CROSS) && (down & SCE_CTRL_LTRIGGER);
        in.inspect = (pressed & SCE_CTRL_CROSS) && !in.order;
        if (in.order) in.zoom = 0;
        in.reset = pressed & SCE_CTRL_START;
        return in;
    }
};

void draw(Renderer &renderer, const char *title, const char *line,
          const char *hint, const char *footer, int percent = -1)
{
    Frame frame;
    drawPage(frame,title,line,hint,footer,percent);
    renderer.render(frame);
}

void dismiss(Pad &pad)
{
    pad.read();
    do {
        sceDisplayWaitVblankStart();
        pad.read();
    } while (!(pad.pressed & (SCE_CTRL_CROSS | SCE_CTRL_CIRCLE)));
}

// Independent framebuffer for a startup failure, including GXM context
// creation failures. No GPU resource may still own the screen here.
void fatal(const char *message)
{
    Frame frame;
    drawPage(frame,"STARTUP STOPPED",message,"CHECK THE INSTALLATION AND DATA FILES","CIRCLE  CLOSE");
    int block = sceKernelAllocMemBlock("DAO error",SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,2*1024*1024,nullptr);
    void *base = nullptr;
    if (block < 0 || sceKernelGetMemBlockBase(block,&base) < 0) return;
    auto *pixels = static_cast<std::uint32_t *>(base);
    std::fill_n(pixels,960*544,frame.clear);
    for (const auto r : frame.ui)
        for (unsigned i = 0; i < r.h; ++i)
            std::fill_n(pixels+(r.y+i)*960+r.x,r.w,r.rgba);
    SceDisplayFrameBuf fb{};
    fb.size = sizeof(fb);
    fb.base = base;
    fb.pitch = 960;
    fb.width = 960;
    fb.height = 544;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    if (sceDisplaySetFrameBuf(&fb,SCE_DISPLAY_SETBUF_NEXTFRAME) >= 0)
        while (!device::exitPressed()) sceDisplayWaitVblankStart();
}

class App {
public:
    explicit App(Renderer &r, Checkpoint p) : renderer(r), previous(p)
    {
#ifdef DAO_AREA_CAMPAIGN
        SceIoStat info{};
        campaignAvailable=sceIoGetstat("ux0:data/dao-area/campaign/start.txt",&info)>=0;
        campaignSelected=campaignAvailable;
#endif
    }

    void run()
    {
        pad.read();
        // Holding Triangle while opening the app also works if an asset is missing.
        bool startLink = pad.down & linkButton;
        while (true) {
            try {
                if (startLink) {
                    startLink = false;
                    link();
                    continue;
                }
                if (!load()) { leave(); break; }
                const auto action = play();
                leave();
                if (!action) break;
                if (action & linkButton) link();
                else if (action & SCE_CTRL_SELECT) nextArea();
                else localTest(bool(action & SCE_CTRL_DOWN),
                               (action & SCE_CTRL_DOWN) && (pad.down & SCE_CTRL_LTRIGGER));
            } catch (const std::exception &e) {
                leave();
                checkpoint(storage,Phase::failure,area);
                draw(renderer,"AREA UNAVAILABLE",e.what(),"CROSS  RETRY     SELECT  NEXT AREA",
                     "TRIANGLE  LINK     CIRCLE  CLOSE");
                pad.read();
                while (true) {
                    sceDisplayWaitVblankStart();
                    pad.read();
                    if (pad.pressed & SCE_CTRL_CIRCLE) return;
                    if (pad.pressed & SCE_CTRL_CROSS) break;
                    if (pad.pressed & SCE_CTRL_SELECT) { nextArea(); break; }
                    if (pad.pressed & linkButton) { startLink = true; break; }
                }
            }
        }
    }

private:
    void leave()
    {
#ifdef DAO_AREA_CAMPAIGN
        campaign.reset();
#endif
        scene.reset();
    }

    const Scene &displayScene() const
    {
#ifdef DAO_AREA_CAMPAIGN
        if (campaign) return campaign->game().scene();
#endif
        return *scene;
    }

    void nextArea()
    {
#ifdef DAO_AREA_CAMPAIGN
        if (campaignSelected) { campaignSelected=false; area=AreaId::forest; return; }
        if (area==AreaId::denerim && campaignAvailable) { campaignSelected=true; return; }
#endif
        area=AreaId((unsigned(area)+1)%3);
    }

#ifdef DAO_AREA_CAMPAIGN
    bool createCharacter()
    {
        Frame frame;
        pad.read();
        unsigned held=0, repeat=0;
        while (const auto *menu=campaign->game().creator()) {
            if (menu->cancelled()) return false;
            const auto size=sizes[resolution];
            campaign->game().creationFrame(renderer,frame,size.width,size.height,pad.sample(false));
            renderer.render(frame);
            sceDisplayWaitVblankStart();
            pad.read();
            unsigned pressed=pad.pressed;
            const unsigned direction=pad.down & (SCE_CTRL_UP|SCE_CTRL_DOWN);
            if (!direction || direction!=held) {
                repeat=0;
                held=direction;
            } else if (++repeat>=20 && repeat%5==0) pressed|=direction;
            if (const auto key=buttons.key(pressed)) campaign->game().creationKey(*key);
        }
        return true;
    }

    void transfer()
    {
        draw(renderer,"CAMPAIGN","READING AREA DATA","WAITING FOR COLLISION AND GEOMETRY","");
        while (!campaign->game().ready()) sceDisplayWaitVblankStart();
        campaign->finish(renderer);
    }

    ui::Panel::Key panelInput(const ui::Panel &panel)
    {
        Frame page;
        page.clear=0xff191714u;
        panel.draw(page);
        for (;;) {
            renderer.render(page);
            sceDisplayWaitVblankStart();
            pad.read();
            if (const auto key=buttons.key(pad.pressed)) return *key;
        }
    }

    bool confirmLeave(adventure::CampaignButtons::Action action)
    {
        adventure::LeaveCampaign prompt(action);
        for (;;) {
            if (const auto result=prompt.press(panelInput(prompt.panel()))) return *result;
        }
    }

    adventure::Saves::Result filesMenu(adventure::Saves::Mode mode)
    {
        using Saves=adventure::Saves;
        Saves slots(*campaign,mode);
        for (;;) {
            while (slots.result()==Saves::Result::browsing)
                slots.press(panelInput(slots.panel()));
            try {
                if (slots.result()==Saves::Result::load) {
                    draw(renderer,"LOAD GAME","OPENING CAMPAIGN SAVE","","");
                    campaign->load(slots.slot(),renderer,slots.previous(),[&](unsigned n,unsigned total) {
                        const int progress=total ? int(100ull*n/total) : 0;
                        draw(renderer,"LOAD GAME","RESTORING CAMPAIGN","","",progress);
                    });
                    pad.read();
                } else if (slots.result()==Saves::Result::save) {
                    campaign->save(slots.slot());
                    draw(renderer,"SAVE GAME","GAME SAVED ON THIS DEVICE","","CROSS  CONTINUE");
                    dismiss(pad);
                }
                return slots.result();
            } catch (const std::exception &error) {
                draw(renderer,"CAMPAIGN SAVE",error.what(),"","CROSS  RETURN TO SAVE LIST");
                dismiss(pad);
                slots.retry(*campaign);
            }
        }
    }

    bool handleMenu()
    {
        if (!campaign || campaign->game().busy()) return false;
        if (!campaign->game().paused()) {
            if (buttons.action(pad.pressed)!=adventure::CampaignButtons::Action::pause) return false;
            campaign->pause();
            return true;
        }
        if (const auto key=buttons.key(pad.pressed)) {
            const auto action=campaign->press(*key);
            if (action==adventure::Play::Action::save) filesMenu(adventure::Saves::Mode::save);
            if (action==adventure::Play::Action::load) filesMenu(adventure::Saves::Mode::load);
        }
        return true;
    }
#endif

    void link()
    {
        const auto *reason = linked(storage,renderer,previous);
        if (reason) {
            draw(renderer,"LINK CLOSED",reason,"REOPEN THE WINDOWS HELPER TO PAIR","CROSS  CONTINUE");
            dismiss(pad);
        }
        while (device::exitPressed()) sceDisplayWaitVblankStart();
    }

    bool load()
    {
        leave();
        selectNeon(neonAvailable());
        checkpoint(storage,Phase::loading,area);
        const auto size = sizes[resolution];
        renderer.resize(size.width,size.height);
#ifdef DAO_AREA_CAMPAIGN
        if (campaignSelected) {
            auto content=adventure::Files::read(std::string(storage)+"/campaign",textureBudget);
            campaign=std::make_unique<adventure::Play>(std::move(content),std::string(storage)+"/saves");
            const auto choice=filesMenu(adventure::Saves::Mode::startup);
            if (choice==adventure::Saves::Result::back) return false;
            if (choice==adventure::Saves::Result::load) return true;
            if (campaign->game().creator() && !createCharacter()) return false;
            transfer();
            return true;
        }
#endif
        draw(renderer,areaTitle(area),"READING AREA DATA","LEFT STICK  WALK     RIGHT STICK  LOOK",
             "SQUARE  CONTROLS     TRIANGLE  LINK");
        AreaLoader files(storage,area,textureBudget);
        while (!files.ready()) sceDisplayWaitVblankStart();
        auto pack = files.take();
        checkpoint(storage,Phase::upload,area);
        draw(renderer,areaTitle(area),"BUILDING COLLISION AND GRAPHICS","CROSS  INSPECT     SELECT  CHANGE AREA",
             "SQUARE  CONTROLS     TRIANGLE  LINK");
        scene = std::make_unique<Scene>(std::move(pack),renderer);
        checkpoint(storage,Phase::firstFrame,area);
        return true;
    }

    unsigned play()
    {
        Frame frame;
        Overlay overlay;
        pad.read();
        auto before = micros();
        auto sampleStart = before;
        unsigned frames = 0;
        double accum = 1, simTime = 0, waitTime = 0;
        std::uint64_t hold = 0;
        bool inspected = false, reset = false, order = false, first = true;
        bool closingMenu=false;
        float lastFraction=1.f;
        auto lastVblank = unsigned(sceDisplayGetVcount());
        for (;;) {
            pad.read();
            bool menuInput=false;
            unsigned action=pad.pressed & (SCE_CTRL_SELECT | linkButton | SCE_CTRL_UP | SCE_CTRL_DOWN);
#ifdef DAO_AREA_CAMPAIGN
            if (campaign) {
                // Up/Down are navigation only. An extra press after the last
                // reply must never leave an unsaved campaign for a benchmark.
                action=0;
                menuInput=handleMenu();
                if (!menuInput) {
                    using Action=adventure::CampaignButtons::Action;
                    const auto request=buttons.action(pad.pressed);
                    if (request==Action::explorer || request==Action::linked) {
                        if (confirmLeave(request)) return request==Action::linked ? linkButton : unsigned(SCE_CTRL_SELECT);
                        menuInput=true;
                    }
                }
            }
#endif
            if (menuInput) {
                // No pending world input may leak through the modal panel.
                inspected=reset=order=false;
                closingMenu=true;
                hold=0;
                pad.pressed=0;
            }
            if (!(pad.down & SCE_CTRL_CIRCLE)) closingMenu=false;
            if (action) return action;
            const auto now = micros();
            if (!menuInput && !closingMenu && (pad.down & SCE_CTRL_CIRCLE)) {
                if (!hold) hold = now;
                if (now - hold >= 900000) return 0;
            } else hold = 0;
            if ((pad.pressed & SCE_CTRL_SQUARE) && (pad.down & SCE_CTRL_LTRIGGER)) {
                fullRate = !fullRate;
                overlay.mode = Overlay::Mode::timings;
            } else if (pad.pressed & SCE_CTRL_SQUARE)
                overlay.mode = Overlay::Mode((unsigned(overlay.mode)+1)%4);
            if (pad.pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT)) {
                resolution = (resolution + ((pad.pressed & SCE_CTRL_RIGHT) ? 1 : 2))%3;
                renderer.resize(sizes[resolution].width,sizes[resolution].height);
                overlay.mode = Overlay::Mode::timings;
            }
            overlay.width = sizes[resolution].width;
            overlay.height = sizes[resolution].height;
            overlay.targetHz = fullRate ? 60 : 30;
            auto input = menuInput ? Input{} : pad.sample(displayScene().hasCompanion());
#ifdef DAO_AREA_CAMPAIGN
            if (campaign && input.inspect && (pad.down & SCE_CTRL_RTRIGGER)) {
                input.inspect=false;
                input.zoom=0;
                campaign->quickAttack();
            }
#endif
            if ((pad.down & SCE_CTRL_LTRIGGER) && (pad.down & SCE_CTRL_SQUARE)) input.zoom = 0;
            inspected |= input.inspect;
            reset |= input.reset;
            order |= input.order;
            // Game simulation is fixed at 30 Hz. Never replay an entire
            // suspension as a burst of movement on return from LiveArea.
            const auto elapsed = now - before;
            before = now;
            if (!menuInput) accum = elapsed > 250000 ? 1. : std::min(4.,accum + elapsed * 30.e-6);
            const auto start = micros();
            while (!menuInput && accum >= 1) {
                input.inspect = inspected;
                input.reset = reset;
                input.order = order;
#ifdef DAO_AREA_CAMPAIGN
                if (campaign) campaign->tick(input);
                else
#endif
                    scene->tick(input);
                inspected = reset = order = false;
                accum -= 1;
            }
            simTime += micros() - start;
            if (!menuInput) lastFraction=fullRate ? float(accum) : 1.f;
            const auto fraction=lastFraction;
#ifdef DAO_AREA_CAMPAIGN
            if (campaign) {
                if (campaign->game().busy()) {
                    // Don't include a file transfer in either the next tick
                    // or the FPS window. Clear views into the retired scene.
                    frame={};
                    transfer();
                    before=sampleStart=micros();
                    accum=1;
                    frames=0;
                    simTime=waitTime=0;
                    overlay.fps=0;
                    lastVblank=unsigned(sceDisplayGetVcount());
                    hold=0;
                    pad.read();
                    continue;
                }
                campaign->game().prepare(frame,overlay.width,overlay.height,fraction);
            } else
#endif
                scene->prepare(frame,overlay.width,overlay.height,fraction);
            frame.paced = !fullRate;
            overlay.run = hold ? "HOLD CIRCLE TO CLOSE" : nullptr;
#ifdef DAO_AREA_CAMPAIGN
            if (!hold && campaign) overlay.run=campaign->game().message();
#endif
            if (overlay.mode == Overlay::Mode::timings) overlay.cache = renderer.textureStats();
#ifdef DAO_AREA_CAMPAIGN
            if (campaign && campaign->game().paused()) campaign->game().overlay(frame);
            else
#endif
                drawHud(frame,displayScene(),overlay);
#ifdef DAO_AREA_CAMPAIGN
            if (campaign && overlay.mode==Overlay::Mode::minimal) {
                campaign->game().combatOverlay(frame);
                if (!overlay.run && !(pad.down & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)))
                    adventure::drawInteractionHud(frame,campaign->game().interactionHint());
            }
#endif
            const auto timing = renderer.render(frame);
            waitTime += timing.waitMs;
            if (first) {
                checkpoint(storage,Phase::playing,area);
                first = false;
            }
            // Submission or a frame fence may already have used the budget.
            while (refreshDelta(unsigned(sceDisplayGetVcount()),lastVblank) < (fullRate ? 1u : 2u))
                if (sceDisplayWaitVblankStart() < 0) throw std::runtime_error("VBLANK FAILED");
            lastVblank = unsigned(sceDisplayGetVcount());
            ++frames;
            const auto end = micros();
            if (end - sampleStart >= 500000) {
                overlay.fps = float(frames * 1.e6 / (end-sampleStart));
                overlay.frameMs = float((end-sampleStart)*.001 / frames);
                overlay.waitMs = float(waitTime/frames);
                overlay.tickMs = float(simTime*.001/frames);
                frames = 0;
                simTime = waitTime = 0;
                sampleStart = end;
            }
        }
    }

    bool fullRate = true;

    void localTest(bool video, bool paced)
    {
        const std::string directory(storage);
        const auto phase = video ? Phase::render : Phase::physics;
        const Benchmark job{directory,std::string(32,'0'),area,device::exitPressed,
            [&](const char *label, int percent) {
                checkpoint(storage,phase,area,unsigned(percent));
                draw(renderer,areaTitle(area),label,"LOCAL BENCHMARK IN PROGRESS","CIRCLE  CANCEL",percent);
            }};
        try {
            const auto csv = paced ? pace::benchmark(job,renderer) :
                             video ? graphicsBenchmark(job,renderer) : physicsBenchmark(job);
            const bool saved = saveReport(directory,area,video,csv,paced);
            const auto *title = csv.find(",FAIL\n") == std::string::npos ? "CHECKS PASSED" : "CHECK FAILURES";
            draw(renderer,title,areaTitle(area),saved ? "CSV SAVED IN UX0:DATA/DAO-AREA" : "CSV SAVE FAILED",
                 "CROSS  RETURN TO AREA");
            dismiss(pad);
        } catch (...) {
            if (!device::exitPressed()) throw;
            while (device::exitPressed()) sceDisplayWaitVblankStart();
        }
    }

    Renderer &renderer;
    Checkpoint previous;
    AreaId area = AreaId::forest;
    unsigned resolution = 0;
    Pad pad;
    std::unique_ptr<Scene> scene;
#ifdef DAO_AREA_CAMPAIGN
    std::unique_ptr<adventure::Play> campaign;
    bool campaignAvailable=false, campaignSelected=false;
#endif
};
} // namespace
} // namespace dao::vita

int main()
{
    using namespace dao::vita;
    sceIoMkdir("ux0:data",0777);
    sceIoMkdir(storage,0777);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    const auto previous = previousCheckpoint(storage);
    checkpoint(storage,Phase::startup,AreaId::forest);
    try {
        auto renderer = makeGxmRenderer(960,544);
        App app(*renderer,previous);
        app.run();
        checkpoint(storage,Phase::clean,AreaId::forest);
    } catch (const std::exception &e) {
        fatal(e.what());
    }
    sceKernelExitProcess(0);
    return 0;
}
