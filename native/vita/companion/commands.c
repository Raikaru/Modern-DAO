// Adapted from devnoname120/VitaCompanion src/cmd_definitions.c
// and src/nosleep.c. Copyright (c) 2019 devnoname120. MIT license.
// The DAO edition has no command interpreter. Only the test title can
// be requested and the owner must have closed other applications.
#include "trail.h"

#include <psp2/appmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

bool any_app_running(void)
{
    SceInt32 ids[8];
    // Query errors must also prevent a launch.
    return sceAppMgrGetRunningAppIdListForShell(ids, 8) != 0;
}

bool launch_qa(void)
{
    static const char uri[] = "psgm:play?titleid=" TRAIL_TITLE;
    if (any_app_running()) return false;
    // A short QA test may have finished by the time we check again.
    // Never try a second launch while the shell is switching applications.
    return sceAppMgrLaunchAppByUri(0x20000, uri) >= 0;
}

void quit_qa(void)
{
    sceAppMgrDestroyAppByName(TRAIL_TITLE);
}

bool connected_power(void)
{
    return scePowerIsPowerOnline() == 1;
}

#ifdef TRAIL_USB
// A PC's USB port can supply data without charging a powered-on Vita.
// Refuse a new battery-only run below half charge or on a failed reading.
bool usb_battery_ready(void)
{
    int percent = scePowerGetBatteryLifePercent();
    return percent >= 50 && percent <= 100;
}
#endif

void keep_awake(void)
{
    // Leave brightness, the panel timeout and clocks under owner control.
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
}

bool random_data(uint8_t *out, unsigned size)
{
    return size <= 64 && sceKernelGetRandomNumber(out, size) == 0;
}
