#include "qa.h"
#include "app_heap.h"
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#ifdef DAO_AREA_QA_VCUSB
#include <psp2/kernel/threadmgr.h>
#include "qa_power.h"
// The PC verifies the signature over the complete program before using
// this compatibility marker. The marker itself is not an authorization.
extern "C" const char daoQaUsbPolicy[] = "DAOQA1-VCUSB-POWER-1";
#endif

extern "C" {
unsigned int _newlib_heap_size_user = dao::vita::appHeapBytes;
// Read by vita-elf-create. The default of 256 KiB overflows while a save loads.
unsigned int sceUserMainThreadStackSize = 2u << 20;
unsigned int _newlib_stack_size = 1u << 20;
}

namespace {
bool stopRequested(bool active)
{
    SceCtrlData pad{};
    if (sceCtrlPeekBufferPositive(0,&pad,1) > 0 && (pad.buttons & SCE_CTRL_CIRCLE)) return true;
#ifdef DAO_AREA_QA_VCUSB
    // Stock VitaCompanion has no battery status operation. Use the same
    // local pause as Circle before consuming a request or creating GXM.
    if (!active && !dao::vita::qaPowerReady(scePowerIsPowerOnline(),scePowerGetBatteryLifePercent()))
        return true;
#endif
    // The relay can be suspended while this title is in the foreground.
    // Never change settings or prevent idle sleep on battery power.
    if (active) {
        static std::uint64_t next = 0;
        const auto now = sceKernelGetProcessTimeWide();
        if (now >= next) {
            next = now + 10'000'000;
            if (scePowerIsPowerOnline() == SCE_TRUE)
                sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        }
    }
    return false;
}
} // namespace

int main()
{
    using namespace dao::vita;
#ifdef DAO_AREA_QA_VCUSB
    const auto started = sceKernelGetProcessTimeWide();
#endif
    const int outcome = qaMailbox("ux0:data/dao-area","ux0:data/dao-trail-qa",
        [] { return makeGxmRenderer(960,544); },stopRequested);
#ifdef DAO_AREA_QA_VCUSB
    // VitaCompanion 1.13 checks for a running title at 2.5 s and can
    // otherwise issue a second launch for a status test that just exited.
    // Delay only process exit, outside the benchmark and report timing.
    constexpr unsigned launchWindowUs = 3'000'000;
    const auto elapsed = sceKernelGetProcessTimeWide() - started;
    if (elapsed < launchWindowUs) sceKernelDelayThread(launchWindowUs - elapsed);
#endif
    sceKernelExitProcess(outcome);
    return outcome;
}
