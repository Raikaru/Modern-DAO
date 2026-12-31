// Linux single-player host. Report unavailable hardware and networking
// explicitly. There is no socket creation or fallback network path.
#include "AMDMultiGPU.h"
#include "NVAPI_unit_01.h"
#include "CKeyboardLCD.h"
#include "DirtySDK/NetCrit.h"
#include "DirtySDK/Net.h"
#include "DirtySDK/Socket.h"
#include "DirtySDK/NetConn.h"
#include "DirtySDK/ProtoSSL.h"
#include <chrono>
#include <mutex>

int AMDMultiGPU::GetGPUCount()
{
    return 1;
}
int NvAPI_Initialize()
{
    return -2;
}
int NvAPI_GetErrorMessage(int, char *msg)
{
    if (msg)
        std::strcpy(msg, "NVAPI is unavailable on this platform");
    return -2;
}
int NvAPI_D3D_RegisterApp(void *, unsigned)
{
    return -2;
}
int NvAPI_EnumLogicalGPUs(void *, unsigned *)
{
    return -2;
}
int NvAPI_EnumPhysicalGPUs(void *, unsigned *)
{
    return -2;
}
int NvAPI_D3D_GetCurrentSLIState(void *, void *)
{
    return -2;
}
int NvAPI_D3D9_QueryAAOverrideMode(void *, int *, int *, int *)
{
    return -2;
}
CKeyboardLCD::CKeyboardLCD()
    : lcd(), characterNameText(), healthText(), manaOrStaminaText(), characterUpdateElapsedSeconds(),
      leftStatBitmapControl(), rightStatBitmapControl(), firstPageBitmapControl(), leftStatBitmap(),
      rightStatBitmap(), firstPageBitmap()
{
}
CKeyboardLCD::~CKeyboardLCD() = default;
void CKeyboardLCD::Refresh()
{
}
void CKeyboardLCD::Initialize()
{
}
void CKeyboardLCD::UpdateCharacterInfo(CCParty *, float, unsigned char)
{
}
void CKeyboardLCD::ShowLoading()
{
}

namespace DirtySDK
{
unsigned NetTick()
{
    using namespace std::chrono;
    return unsigned(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
#ifdef _WIN32
static CRITICAL_SECTION *critical(NetCrit *c)
{
    static CRITICAL_SECTION shared;
    static const bool ready = (InitializeCriticalSection(&shared), true);
    (void)ready;
    return c ? &c->section : &shared;
}
void NetCritInit(NetCrit *c, const char *)
{
    if (c)
    {
        *c = {};
        InitializeCriticalSection(&c->section);
    }
}
void NetCritKill(NetCrit *c)
{
    if (c)
        DeleteCriticalSection(&c->section);
}
void NetCritEnter(NetCrit *c)
{
    EnterCriticalSection(critical(c));
}
void NetCritLeave(NetCrit *c)
{
    LeaveCriticalSection(critical(c));
}
int NetCritTry(NetCrit *c)
{
    return TryEnterCriticalSection(critical(c));
}
#else
static std::recursive_mutex &critical(NetCrit *c)
{
    static std::recursive_mutex shared;
    return c ? *c->section : shared;
}
void NetCritInit(NetCrit *c, const char *)
{
    if (c)
    {
        *c = {};
        InitializeCriticalSection(&c->section);
    }
}
void NetCritKill(NetCrit *c)
{
    if (c)
        DeleteCriticalSection(&c->section);
}
void NetCritEnter(NetCrit *c)
{
    critical(c).lock();
}
void NetCritLeave(NetCrit *c)
{
    critical(c).unlock();
}
int NetCritTry(NetCrit *c)
{
    return critical(c).try_lock();
}
#endif
unsigned NetConnStartup(const char *)
{
    return unsigned(-1);
}
int NetConnConnect(const void *, const char *, int)
{
    return -1;
}
int NetConnDisconnect()
{
    return 0;
}
int NetConnShutdown(unsigned)
{
    return 0;
}
int NetConnStatus(int selector, int, void *, int)
{
    if (selector == 'addr' || selector == 'onln' || selector == 'open')
        return 0;
    if (selector == 'conn')
        return '-off';
    return -1;
}
int SocketControl(SocketRec *, int, int, void *, void *)
{
    return -1;
}
unsigned short SocketHtons(unsigned short n)
{
    return __builtin_bswap16(n);
}
unsigned short SocketNtohs(unsigned short n)
{
    return __builtin_bswap16(n);
}
unsigned SocketHtonl(unsigned n)
{
    return __builtin_bswap32(n);
}
unsigned SocketNtohl(unsigned n)
{
    return __builtin_bswap32(n);
}
SocketLookupRec *SocketLookup(const char *, int)
{
    return nullptr;
}
ProtoSSLRef *ProtoSSLCreate()
{
    return nullptr;
}
ProtoSSLRef *ProtoSSLAccept(ProtoSSLRef *, int, sockaddr_in *, int *)
{
    return nullptr;
}
int ProtoSSLConnect(ProtoSSLRef *, int, const char *, unsigned, int)
{
    return -1;
}
int ProtoSSLDisconnect(ProtoSSLRef *)
{
    return -1;
}
void ProtoSSLDestroy(ProtoSSLRef *)
{
}
void ProtoSSLUpdate(ProtoSSLRef *)
{
}
int ProtoSSLRecv(ProtoSSLRef *, char *, int)
{
    return -1;
}
int ProtoSSLSend(ProtoSSLRef *, const char *, int)
{
    return -1;
}
int ProtoSSLStat(ProtoSSLRef *, int, void *, int)
{
    return -1;
}
} // namespace DirtySDK

#ifdef _WIN32
// The Windows socket and tracking code is left out of this offline build. The
// Linux link drops the code that calls it; PE linkers still want the names.
namespace DirtySDK
{
NetCrit *g_netIdleCritPtr = nullptr;
SocketRec *SocketOpen(int, int, int)
{
    return nullptr;
}
void SocketClose(SocketRec *)
{
}
int SocketBind(SocketRec *, const sockaddr *, int)
{
    return -1;
}
int SocketSendto(SocketRec *, const char *, int, int, const sockaddr *, int)
{
    return -1;
}
int SocketRecvfrom(SocketRec *, char *, int, int, sockaddr *, int *)
{
    return -1;
}
} // namespace DirtySDK

// EASTL leaves its named array allocation to the program.
void *operator new[](size_t size, const char *, int, unsigned, const char *, int)
{
    return ::operator new[](size);
}
#endif
