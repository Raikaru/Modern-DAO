// DAO build of the VitaCompanion user module. Based on src/main.c,
// src/net.c and src/cmd.c by devnoname120. See VitaCompanion-LICENSE.
// The USB edition requires a separately installed stock USB provider.
// No FTP, input injection, plugin loading or general commands.
#include "trail.h"

#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#ifndef TRAIL_USB
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#endif
#include <stdatomic.h>
#include <string.h>

static atomic_bool run;
static SceUID worker = -1;

// SceShell owns the C runtime and network. Never initialize or terminate
// either on its behalf. The freestanding module has no heap.
void *memset(void *p, int val, size_t n) { return sceClibMemset(p, val, n); }
void *memcpy(void *dst, const void *src, size_t n) { return sceClibMemcpy(dst, src, n); }
int memcmp(const void *a, const void *b, size_t n) { return sceClibMemcmp(a, b, n); }

#ifdef TRAIL_USB
bool usb_running(void) { return run; }
#else
static Channel channel;
static uint64_t deadline;

static bool private_lan(uint32_t ip)
{
    return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8;
}

static bool local_address(SceNetInAddr *ip)
{
    int state = 0;
    int rc = sceNetCtlInetGetState(&state);
    if (rc < 0 || state != SCE_NETCTL_STATE_CONNECTED) {
        link_state(rc < 0 ? "NETCTL" : "WIFI", rc < 0 ? rc : state);
        return false;
    }
    SceNetCtlInfo info = {0};
    rc = sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info);
    if (rc < 0) { link_state("IP-INFO", rc); return false; }
    info.ip_address[15] = 0;
    rc = sceNetInetPton(SCE_NET_AF_INET, info.ip_address, ip);
    if (rc != 1 || !private_lan(sceNetNtohl(ip->s_addr))) {
        link_state("PRIVATE-LAN", rc);
        return false;
    }
    return true;
}

static bool would_block(int rc)
{
    if (rc == -1) {
        int e = *sceNetErrnoLoc();
        return e == SCE_NET_EAGAIN || e == SCE_NET_EINTR;
    }
    return (unsigned)rc == SCE_NET_ERROR_EAGAIN || (unsigned)rc == SCE_NET_ERROR_EINTR;
}

static bool set_option(int fd, int option)
{
    int enabled = 1;
    return sceNetSetsockopt(fd, SCE_NET_SOL_SOCKET, option, &enabled, sizeof enabled) == 0;
}

static int open_listener(SceNetInAddr address)
{
    SceNetSockaddrIn local = {0};
    local.sin_len = sizeof local;
    local.sin_family = SCE_NET_AF_INET;
    local.sin_addr = address;
    local.sin_port = sceNetHtons(TRAIL_PORT);
    int fd = sceNetSocket("dao-trail", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (fd < 0) { link_state("SOCKET", fd); return -1; }
    set_option(fd, SCE_NET_SO_REUSEADDR);
    if (!set_option(fd, SCE_NET_SO_NBIO)) {
        link_state("NONBLOCK", 0);
        sceNetSocketClose(fd);
        return -1;
    }
    int rc = sceNetBind(fd, (SceNetSockaddr *)&local, sizeof local);
    if (rc < 0) { link_state("BIND", rc); sceNetSocketClose(fd); return -1; }
    rc = sceNetListen(fd, 2);
    if (rc < 0) { link_state("LISTEN", rc); sceNetSocketClose(fd); return -1; }
    link_state("READY", 0);
    return fd;
}

bool transfer(int fd, uint8_t *data, unsigned size, bool writing)
{
    uint64_t limit = sceKernelGetProcessTimeWide() + 8000000;
    while (size && run) {
        uint64_t now = sceKernelGetProcessTimeWide();
        if (now >= limit || now >= deadline) return false;
        int n = writing ? sceNetSend(fd, data, size, 0) : sceNetRecv(fd, data, size, 0);
        if (n < 0 && would_block(n)) {
            sceKernelDelayThread(2000);
            continue;
        }
        if (n <= 0 || (unsigned)n > size) return false;
        data += n;
        size -= (unsigned)n;
    }
    return !size;
}

static int net_thread(unsigned int argc, void *argv)
{
    (void)argc;
    (void)argv;
    int listener = -1;
    SceNetInAddr bound = {0};
    // Allow the shell's own NetCtl initialization and memory-card mount.
    for (int i=0; run && i<40; ++i) sceKernelDelayThread(250000);
    link_state("THREAD", 0);
    while (run) {
        SceNetInAddr address;
        bool paired = size_of(pairing) == 32;
        if (!paired) link_state("PAIR-FILE", 0);
        paired = paired && local_address(&address);
        if (listener >= 0 && (!paired || bound.s_addr != address.s_addr)) {
            sceNetSocketClose(listener);
            listener = -1;
        }
        if (paired && listener < 0) {
            listener = open_listener(address);
            bound = address;
        }
        for (int i=0; listener >= 0 && run && i < 10; ++i) {
            SceNetSockaddrIn client = {0};
            unsigned addrlen = sizeof client;
            int fd = sceNetAccept(listener, (SceNetSockaddr *)&client, &addrlen);
            if (fd < 0) {
                if (!would_block(fd)) {
                    link_state("ACCEPT", fd);
                    sceNetSocketClose(listener);
                    listener = -1;
                    break;
                }
                sceKernelDelayThread(100000);
                continue;
            }
            if (client.sin_family == SCE_NET_AF_INET &&
                private_lan(sceNetNtohl(client.sin_addr.s_addr)) && set_option(fd, SCE_NET_SO_NBIO)) {
                deadline = sceKernelGetProcessTimeWide() + 120000000;
                accept_session(&channel, fd);
            }
            sceNetSocketClose(fd);
            break;
        }
        if (listener < 0 && run) sceKernelDelayThread(1000000);
    }
    if (listener >= 0) sceNetSocketClose(listener);
    return 0;
}
#endif

int module_start(SceSize argc, const void *args);
int module_stop(SceSize argc, const void *args);
int _start(SceSize argc, const void *args) __attribute__((weak, alias("module_start")));

int module_start(SceSize argc, const void *args)
{
    (void)argc;
    (void)args;
    run = true;
    // Use the same worker priority as VitaCompanion in SceShell.
#ifdef TRAIL_USB
    worker = sceKernelCreateThread("DAO Trail USB", usb_worker, 0x40, 0x10000, 0, 0, NULL);
#else
    worker = sceKernelCreateThread("DAO Trail", net_thread, 0x40, 0x10000, 0, 0, NULL);
#endif
    if (worker < 0) { link_state("THREAD-CREATE", worker); return worker; }
    int result = sceKernelStartThread(worker, 0, NULL);
    if (result < 0) {
        link_state("THREAD-START", result);
        run = false;
        sceKernelDeleteThread(worker);
        worker = -1;
        return result;
    }
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args)
{
    (void)argc;
    (void)args;
    run = false;
    if (worker >= 0) {
        sceKernelWaitThreadEnd(worker, NULL, NULL);
        sceKernelDeleteThread(worker);
        worker = -1;
    }
    return SCE_KERNEL_STOP_SUCCESS;
}
