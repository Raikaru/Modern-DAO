// ARM Linux simulator for the real Vita user module's worker, socket,
// status, power and application paths. The Sce* declarations are from
// VitaSDK. These test services are never compiled into a Vita binary.
// A test can only bind to loopback and request a local launch marker.
#include "../trail.h"
#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

extern int module_start(SceSize, const void *);
extern int module_stop(SceSize, const void *);

static bool marked(const char *file) { return access(file, F_OK) == 0; }

static int mark(const char *file)
{
    int fd = open(file, O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
    return fd < 0 ? -1 : close(fd);
}

// Thread lifecycle and time. Accelerate the initial wait only.
enum { mock_id = 42 };
static pthread_t thread;
static SceKernelThreadEntry entry;
static unsigned ticks;

SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry fn, int priority,
    SceSize stack, SceUInt attr, int affinity, const SceKernelThreadOptParam *opt)
{
    if (!name || !fn || priority != 0x40 || stack != 65536 || attr || affinity ||
        opt || marked("fail-create")) return -2;
    entry = fn;
    return mock_id;
}

static void *worker_main(void *arg)
{
    entry(0, arg);
    return NULL;
}

int sceKernelStartThread(SceUID id, SceSize size, void *arg)
{
    if (id != mock_id || !entry || size || arg || marked("fail-start")) return -3;
    return pthread_create(&thread, NULL, worker_main, NULL) == 0 ? 0 : -4;
}

int sceKernelWaitThreadEnd(SceUID id, int *status, SceUInt *timeout)
{
    if (id != mock_id || status || timeout) return -1;
    return pthread_join(thread, NULL);
}

int sceKernelDeleteThread(SceUID id)
{
    if (id != mock_id || !entry) return -1;
    entry = NULL;
    return 0;
}

int sceKernelDelayThread(SceUInt delay)
{
#ifdef TRAIL_USB
    if (!ticks && delay == 250000)
        while (marked("hold-warmup") && !marked("stop-worker")) usleep(5000);
#endif
    if (ticks < 40 && delay == 250000) { ++ticks; return 0; }
    return usleep(delay >= 100000 ? 10000 : delay);
}

SceUInt64 sceKernelGetProcessTimeWide(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (SceUInt64)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

int sceKernelGetRandomNumber(void *out, SceSize size)
{
    return size <= 64 && !marked("rng-busy") && getrandom(out, size, 0) == (int)size ? 0 : -1;
}

void *sceClibMemset(void *p, int ch, SceSize n) { return memset(p, ch, n); }
void *sceClibMemcpy(void *p, const void *q, SceSize n) { return memcpy(p, q, n); }
int sceClibMemcmp(const void *p, const void *q, SceSize n) { return memcmp(p, q, n); }

// Preserve the data directory names used by the Linux fixtures.
int sceIoGetstat(const char *name, SceIoStat *out)
{
    struct stat st;
    if (lstat(name, &st) < 0 || !S_ISREG(st.st_mode)) return -1;
    out->st_size = st.st_size;
    return 0;
}

SceUID sceIoOpen(const char *name, int flags, SceMode mode)
{
    if (flags == SCE_O_RDONLY) return open(name, O_RDONLY | O_NOFOLLOW);
    if (flags != (SCE_O_WRONLY | SCE_O_TRUNC | SCE_O_CREAT) || mode != 0600) return -1;
    int fd = open(name, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
    if (fd < 0 && errno == ENOENT && !strcmp(name, JOB_DIR "link-state.txt"))
        mark("note-before-card");
    return fd;
}

int sceIoClose(SceUID fd) { return close(fd); }
int sceIoSyncByFd(SceUID fd, int flag) { return flag ? -1 : fsync(fd); }
SceSSize sceIoRead(SceUID fd, void *out, SceSize n) { return read(fd, out, n); }
SceSSize sceIoWrite(SceUID fd, const void *in, SceSize n) { return write(fd, in, n); }
int sceIoRemove(const char *name) { return unlink(name); }
int sceIoRename(const char *from, const char *to) { return marked(to) ? -1 : rename(from, to); }

// The OS status and test title are simulated. No received program or
// console command ever runs in this process.
int sceAppMgrGetRunningAppIdListForShell(SceInt32 *ids, int n)
{
    if (!ids || n < 1 || marked("app-query-failed")) return -1;
    return marked("in-use") ? 1 : 0;
}

int sceAppMgrLaunchAppByUri(int flags, const char *uri)
{
    if (flags != 0x20000 || strcmp(uri, "psgm:play?titleid=" TRAIL_TITLE) ||
        marked("refuse-launch") || mark("in-use")) return -1;
    return mark("launch");
}

int sceAppMgrDestroyAppByName(const char *name)
{
    if (strcmp(name, TRAIL_TITLE)) return -1;
    unlink("launch");
    unlink("in-use");
    return mark("cancelled");
}

SceBool scePowerIsPowerOnline(void) { return !marked("on-battery"); }
int sceKernelPowerTick(SceKernelPowerTickType mode)
{
    return mode == SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND ? 0 : -1;
}

#ifndef TRAIL_USB
// Present a synthetic private address to the worker. Translate to an
// ephemeral IPv4 loopback port only at the simulated OS boundary.
static uint16_t port;
static int net_error;
int *sceNetErrnoLoc(void) { return &net_error; }

int sceNetCtlInetGetState(int *state)
{
    if (ticks != 40 || marked("netctl-pending")) return -5;
    *state = marked("wifi-off") ? SCE_NETCTL_STATE_DISCONNECTED : SCE_NETCTL_STATE_CONNECTED;
    return 0;
}

int sceNetCtlInetGetInfo(int what, SceNetCtlInfo *info)
{
    if (what != SCE_NETCTL_INFO_GET_IP_ADDRESS || marked("no-ip")) return -6;
    strcpy(info->ip_address, marked("public-ip") ? "192.0.2.5" : "10.0.0.2");
    return 0;
}

int sceNetInetPton(int af, const char *in, void *out)
{
    return af == SCE_NET_AF_INET ? inet_pton(AF_INET, in, out) : -1;
}
unsigned int sceNetNtohl(unsigned int addr) { return ntohl(addr); }
unsigned short sceNetHtons(unsigned short val) { return htons(val); }

int sceNetSocket(const char *name, int af, int type, int protocol)
{
    if (!name || af != SCE_NET_AF_INET || type != SCE_NET_SOCK_STREAM ||
        protocol || marked("no-socket")) return -7;
    return socket(AF_INET, SOCK_STREAM, 0);
}

int sceNetSetsockopt(int fd, int level, int opt, const void *value, unsigned n)
{
    if (level != SCE_NET_SOL_SOCKET || n != sizeof(int) || *(const int *)value != 1) return -1;
    if (opt == SCE_NET_SO_REUSEADDR)
        return setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, value, n);
    if (opt != SCE_NET_SO_NBIO || marked("block-mode")) return -1;
    return fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
}

int sceNetBind(int fd, const SceNetSockaddr *addr, unsigned len)
{
    const SceNetSockaddrIn *local = (const SceNetSockaddrIn *)addr;
    if (len != sizeof *local || local->sin_len != len || local->sin_family != SCE_NET_AF_INET ||
        local->sin_port != htons(TRAIL_PORT) || local->sin_addr.s_addr != htonl(0x0a000002) ||
        marked("fail-bind")) return -8;
    struct sockaddr_in ip = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK),
                             .sin_port = port};
    return bind(fd, (struct sockaddr *)&ip, sizeof ip);
}

int sceNetListen(int fd, int backlog)
{
    struct sockaddr_in ip;
    socklen_t len = sizeof ip;
    if (marked("fail-listen") || listen(fd, backlog) < 0 ||
        getsockname(fd, (struct sockaddr *)&ip, &len) < 0) return -9;
    if (!port) {
        port = ip.sin_port;
        printf("%u\n", ntohs(port));
        fflush(stdout);
    }
    return 0;
}

static int translate(int rc)
{
    if (rc >= 0) return rc;
    if (errno == EINTR) return (int)SCE_NET_ERROR_EINTR;
    if (errno != EAGAIN && errno != EWOULDBLOCK) return (int)SCE_NET_ERROR_EIO;
    net_error = SCE_NET_EAGAIN;
    return marked("numeric-errno") ? (int)SCE_NET_ERROR_EAGAIN : -1;
}

int sceNetAccept(int fd, SceNetSockaddr *addr, unsigned *len)
{
    if (*len != sizeof(SceNetSockaddrIn)) return -10;
    struct sockaddr_in peer;
    socklen_t size = sizeof peer;
    int client = accept(fd, (struct sockaddr *)&peer, &size);
    if (client < 0) return translate(client);
    if (peer.sin_addr.s_addr != htonl(INADDR_LOOPBACK)) { close(client); return -10; }
    SceNetSockaddrIn *to = (SceNetSockaddrIn *)addr;
    to->sin_family = SCE_NET_AF_INET;
    to->sin_addr.s_addr = htonl(marked("public-client") ? 0xc0000201 : 0x0a000003);
    return client;
}

// Force partial reads and writes across record and file boundaries.
int sceNetSend(int fd, const void *data, unsigned n, int flags)
{
    return translate(send(fd, data, n > 4093 ? 4093 : n, flags | MSG_NOSIGNAL));
}
int sceNetRecv(int fd, void *data, unsigned n, int flags)
{
    return translate(recv(fd, data, n > 3001 ? 3001 : n, flags));
}
int sceNetSocketClose(int fd) { return close(fd); }
#endif

int main(void)
{
    if (!marked("loopback-only")) return 1;
    signal(SIGPIPE, SIG_IGN);
    if (module_start(0, NULL) != SCE_KERNEL_START_SUCCESS) return 2;
    while (!marked("stop-worker")) usleep(20000);
    return module_stop(0, NULL) != SCE_KERNEL_STOP_SUCCESS || entry != NULL;
}
