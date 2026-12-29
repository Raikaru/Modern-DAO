#include "qa.h"
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>

extern "C" {
unsigned int _newlib_heap_size_user = 128u << 20;
unsigned int _newlib_stack_size = 1u << 20;
}

namespace {
bool stopRequested(bool active)
{
    SceCtrlData pad{};
    if (sceCtrlPeekBufferPositive(0,&pad,1) > 0 && (pad.buttons & SCE_CTRL_CIRCLE)) return true;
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
    const int outcome = qaMailbox("ux0:data/dao-area","ux0:data/dao-trail-qa",
        [] { return makeGxmRenderer(960,544); },stopRequested);
    sceKernelExitProcess(outcome);
    return outcome;
}
