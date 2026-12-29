#include "transport.h"
#include <cstring>

#ifdef DAO_VITA
#include "vita.h"
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace smoke {
namespace {
constexpr std::uint64_t second = 1000000;
constexpr std::uint64_t maxSeconds = 2*60*60;
constexpr int on = 1;

#ifdef DAO_VITA
using Address = SceNetSockaddrIn;
using RawAddress = SceNetSockaddr;
using AddressSize = unsigned;
alignas(64) unsigned char netMemory[512*1024];

constexpr bool privateLan(std::uint32_t ip)
{
    return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8;
}

static_assert(privateLan(0x0a000001) && privateLan(0xac1fffff) && privateLan(0xc0a80102));
static_assert(!privateLan(0) && !privateLan(0x7f000001) && !privateLan(0xac200000));

bool lanAddress(Address &endpoint, char *text)
{
    SceNetCtlInfo info{};
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) < 0) return false;
    info.ip_address[15] = 0;
    endpoint.sin_len = sizeof(endpoint);
    endpoint.sin_family = SCE_NET_AF_INET;
    endpoint.sin_port = sceNetHtons(Session::port);
    if (sceNetInetPton(SCE_NET_AF_INET, info.ip_address, &endpoint.sin_addr) != 1 ||
        !privateLan(sceNetNtohl(endpoint.sin_addr.s_addr))) return false;
    return sceNetInetNtop(SCE_NET_AF_INET, &endpoint.sin_addr, text, 16) != nullptr;
}

bool allowed(const Address &peer)
{
    return peer.sin_family == SCE_NET_AF_INET && privateLan(sceNetNtohl(peer.sin_addr.s_addr));
}

bool pending(int rc)
{
    if (rc == -1) {
        const int code = *sceNetErrnoLoc();
        return code == SCE_NET_EAGAIN || code == SCE_NET_EINTR;
    }
    return unsigned(rc) == SCE_NET_ERROR_EAGAIN || unsigned(rc) == SCE_NET_ERROR_EINTR;
}

bool nonblocking(int fd)
{
    return sceNetSetsockopt(fd, SCE_NET_SOL_SOCKET, SCE_NET_SO_NBIO, &on, sizeof(on)) == 0;
}

void pauseIO() { sceDisplayWaitVblankStart(); }
void closeFd(int fd) { sceNetSocketClose(fd); }
#else
using Address = sockaddr_in;
using RawAddress = sockaddr;
using AddressSize = socklen_t;
volatile std::sig_atomic_t interrupted = 0;
void interrupt(int) { interrupted = 1; }
bool allowed(const Address &peer)
{
    return peer.sin_family == AF_INET && peer.sin_addr.s_addr == htonl(INADDR_LOOPBACK);
}
bool pending(int) { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool nonblocking(int fd)
{
    const int flags = fcntl(fd, F_GETFL, 0);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}
void pauseIO() { usleep(5000); }
void closeFd(int fd) { close(fd); }
#endif
} // namespace

std::uint64_t Session::now()
{
#ifdef DAO_VITA
    return device::micros();
#else
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
#endif
}

bool Session::open()
{
    started = now();
    Address local{};
#ifdef DAO_VITA
    // Pairing and local confirmation precede all networking. Never bind
    // a wildcard address, including when Wi-Fi has no usable address.
    if (sceSysmoduleIsLoaded(SCE_SYSMODULE_NET) != SCE_SYSMODULE_LOADED) {
        if (sceSysmoduleLoadModule(SCE_SYSMODULE_NET) < 0) return false;
        module = true;
    }
    SceNetInitParam params{netMemory, sizeof(netMemory), 0};
    if (sceNetInit(&params) < 0) return false;
    net = true;
    if (sceNetCtlInit() < 0) return false;
    ctl = true;
    if (!lanAddress(local, ip)) return false;
    SceRtcTick tick{};
    if (sceRtcGetCurrentTick(&tick) < 0) return false;
    startTick = tick.tick;
    tickLimit = maxSeconds*sceRtcGetTickResolution();
    if (!tickLimit) return false;
    listener = sceNetSocket("dao-physics", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (listener < 0 || !nonblocking(listener)) return false;
    sceNetSetsockopt(listener, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &on, sizeof(on));
    return sceNetBind(listener, reinterpret_cast<RawAddress *>(&local), sizeof(local)) == 0 &&
           sceNetListen(listener, 1) == 0;
#else
    std::signal(SIGINT, interrupt);
    std::signal(SIGTERM, interrupt);
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    std::strcpy(ip, "127.0.0.1");
    listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0 || !nonblocking(listener)) return false;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    return bind(listener, reinterpret_cast<RawAddress *>(&local), sizeof(local)) == 0 &&
           listen(listener, 1) == 0;
#endif
}

bool Session::stopped()
{
    if (reason || exiting) return true;
    const auto current = now();
    if (current - started >= maxSeconds*second) reason = "TWO HOUR LIMIT REACHED";
#ifdef DAO_VITA
    if (device::exitPressed()) exiting = true;
    if (current >= nextCheck) {
        // Also check wall time in case the user suspended the application.
        SceRtcTick tick{};
        Address present{};
        char text[16]{};
        if (sceRtcGetCurrentTick(&tick) < 0 || tick.tick - startTick >= tickLimit)
            reason = "LINK TIME EXPIRED";
        else if (!lanAddress(present, text) || std::strcmp(text, ip) != 0)
            reason = "WIFI ADDRESS CHANGED";
        else
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        nextCheck = current + second;
    }
#else
    if (interrupted) exiting = true;
#endif
    return reason || exiting;
}

bool Session::nextClient()
{
    Address peer{};
    AddressSize n = sizeof(peer);
#ifdef DAO_VITA
    client = sceNetAccept(listener, reinterpret_cast<RawAddress *>(&peer), &n);
#else
    client = accept(listener, reinterpret_cast<RawAddress *>(&peer), &n);
#endif
    if (client < 0) {
        if (!pending(client)) reason = "LISTENER CLOSED";
        else pauseIO();
        return false;
    }
    if (n != sizeof(peer) || !allowed(peer) || !nonblocking(client)) {
        closeClient();
        return false;
    }
    return true;
}

bool Session::readLine(char *data, size_t capacity, size_t &length)
{
    // Total deadlines also bound clients that send a byte at a time.
    const auto start = now();
    length = 0;
    while (!stopped() && now()-start < 3*second && length < capacity) {
#ifdef DAO_VITA
        const int count = sceNetRecv(client, data+length, capacity-length, 0);
#else
        const int count = int(recv(client, data+length, capacity-length, 0));
#endif
        if (!count) return false;
        if (count < 0) {
            if (!pending(count)) return false;
            pauseIO();
            continue;
        }
        const void *newline = std::memchr(data+length, '\n', count);
        length += count;
        if (newline) return newline == data+length-1;
    }
    return false;
}

bool Session::reply(const char *data, size_t length)
{
    const auto start = now();
    const auto timeout = length > 65536 ? 60*second : 5*second;
    while (!stopped() && now()-start < timeout && length) {
        // A native RGBA readback is larger than the socket send buffer.
        const size_t chunk = length > 16384 ? 16384 : length;
#ifdef DAO_VITA
        const int count = sceNetSend(client, data, chunk, 0);
#else
        const int count = int(send(client, data, chunk, MSG_NOSIGNAL));
#endif
        if (!count) return false;
        if (count < 0) {
            if (!pending(count)) return false;
            pauseIO();
            continue;
        }
        data += count;
        length -= count;
    }
    return length == 0;
}

void Session::closeClient()
{
    if (client >= 0) closeFd(client);
    client = -1;
}

Session::~Session()
{
    closeClient();
    if (listener >= 0) closeFd(listener);
#ifdef DAO_VITA
    if (ctl) sceNetCtlTerm();
    if (net) sceNetTerm();
    if (module) sceSysmoduleUnloadModule(SCE_SYSMODULE_NET);
#endif
}
} // namespace smoke
