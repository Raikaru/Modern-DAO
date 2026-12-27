// The original translation unit of CNetLayerInternal Win32/WinSock methods + WinSockError (0x00A43760..0x00A454D0).

#include "PCH/CorePCH.h"
#include <winsock2.h>
#include "ReceiveUDPTask.h"
#include "AddressTranslationTask.h"
#include "ECBase/ECString.h"
#include "Multithreading/ThreadManager.h"
#include "CNetLayerInternal.h"
#include "Multithreading/Task.h"

extern const unsigned int kNetSocketCount;

extern const int kNetProtocolUdp;

extern const int kNetUdpSocketIndex;

extern const int kNetUdpBroadcastSocketIndex;

extern const unsigned int kNetMaxFrameSize;

extern const unsigned int kNetInvalidEndpointId;

extern const int kNetResolvePending;

extern ECBase::ECString g_emptyString;

extern const unsigned char kNetEndpointKindNone;

extern const unsigned char kNetEndpointKindUdp;

namespace Network
{
void FormatLastWinSockError();
} // namespace Network

namespace dao { namespace port { namespace network {
static_assert(sizeof(Socket) == sizeof(SOCKET), "Native socket must fit the worker argument");

int waitForInput(Socket socket, int microseconds)
{
    if (socket == invalid || microseconds < 0)
        return -1;
    timeval timeout{microseconds / 1000000, microseconds % 1000000};
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(socket, &readable);
    return ::select(0, &readable, nullptr, nullptr, &timeout);
}

bool resolve(const char *name, Address &address)
{
    const auto *host = ::gethostbyname(name);
    if (!host || host->h_addrtype != AF_INET || host->h_length != sizeof(address) ||
        !host->h_addr_list || !host->h_addr_list[0])
        return false;
    std::memcpy(&address, host->h_addr_list[0], sizeof(address));
    return true;
}
}}} // namespace dao::port::network

// FUNCTION: 0x00A40920
int CNetLayerInternal::SendDatagram(int endpointId, const void *data, unsigned int size, int kind, unsigned short port)
{
    const char *payload = static_cast<const char *>(data);
    sockaddr_in sa{};
    if (endpointId == -1 && kind == 1)
    {
        sa.sin_family = AF_INET;
        sa.sin_port = htons(port);
        sa.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        int r = sendto(sockets[3], payload, size, 0, (sockaddr *)&sa, sizeof(sa));
        return r != SOCKET_ERROR;
    }
    if ((unsigned int)endpointId < endpointCapacity && endpointKinds[endpointId] == 1)
    {
        sa.sin_family = AF_INET;
        sa.sin_port = htons(endpointRecords[endpointId].port);
        sa.sin_addr.s_addr = endpointRecords[endpointId].address;
        int r = sendto(sockets[3], payload, size, 0, (sockaddr *)&sa, sizeof(sa));
        return r != SOCKET_ERROR;
    }
    return 0;
}

// FUNCTION: 0x00A43760
CNetLayerInternal::~CNetLayerInternal()
{
    CloseUdpSockets(kNetProtocolUdp);
    for (unsigned int i = 0; i < kNetSocketCount; ++i)
    {
        CloseTcpSocket(i);
        if (sockets[i] != INVALID_SOCKET)
        {
            closesocket(sockets[i]);
            sockets[i] = INVALID_SOCKET;
        }
    }
    ReleaseTables();
    if (networkStarted != 0)
    {
        WSACleanup();
    }
}

// FUNCTION: 0x00A43810
int CNetLayerInternal::CloseUdpSockets(int kind)
{
    if (kind == kNetProtocolUdp)
    {
        // The normal and broadcast slots can refer to the same socket.
        const auto udp = sockets[kNetUdpSocketIndex];
        const auto broadcast = sockets[kNetUdpBroadcastSocketIndex];
        sockets[kNetUdpSocketIndex] = sockets[kNetUdpBroadcastSocketIndex] = INVALID_SOCKET;
        if (udp != INVALID_SOCKET)
            closesocket(udp);
        if (broadcast != INVALID_SOCKET && broadcast != udp)
            closesocket(broadcast);
        return 1;
    }
    return 0;
}

// FUNCTION: 0x00A43880
void CNetLayerInternal::StartNetwork()
{
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 0), &wsaData) == 0)
    {
        if (LOBYTE(wsaData.wVersion) == 2 && HIBYTE(wsaData.wVersion) == 0)
        {
            networkStarted = 1;
            return;
        }
        WSACleanup();
    }
    networkStarted = 0;
}

// FUNCTION: 0x00A43900
int CNetLayerInternal::ReceiveDatagram(int kind, SOCKET socket, int unused, int consume)
{
    int senderLength;
    sockaddr_in sender;
    char data[960];

    sender.sin_family = 0;
    sender.sin_port = 0;
    if (kind != kNetProtocolUdp)
        return 0;
    senderLength = sizeof(sender);
    int size = recvfrom(socket, data, kNetMaxFrameSize, consume ? 0 : MSG_PEEK, (sockaddr *)&sender, &senderLength);
    if (size == SOCKET_ERROR || kind != kNetProtocolUdp)
        return 0;
    unsigned int port = ntohs(sender.sin_port);
    unsigned int endpointId = FindOrAddEndpoint(kind, &sender.sin_addr, 0, port);
    if (endpointId != kNetInvalidEndpointId)
    {
        QueueReceivedDatagram(data, size, endpointId);
    }
    return 0;
}

// FUNCTION: 0x00A439E0
int CNetLayerInternal::FillLocalAddressList(int kind)
{
    char name[256]{};
    if (kind == kNetProtocolUdp)
    {
        localAddressCount = 0;
        u_long addr = htonl(INADDR_LOOPBACK);
        ++localAddressCount;
        localAddresses[0].address = addr;
        int i = 1;
        const auto *h = gethostname(name, sizeof(name) - 1) == 0 ? gethostbyname(name) : nullptr;
        for (; h && h->h_addrtype == AF_INET && h->h_length == 4 && h->h_addr_list &&
               i < 128 && h->h_addr_list[i - 1]; ++i)
        {
            memcpy(&localAddresses[i].address, h->h_addr_list[i - 1], sizeof(localAddresses[i].address));
            ++localAddressCount;
        }
        localAddressesFilled = 1;
    }
    return 1;
}

// FUNCTION: 0x00A43AB0
int CNetLayerInternal::PollResolveHost()
{
    resolveMutex.Lock(-1);
    int result;
    if (resolving == 0)
        result = 0;
    else if (resolveFinished == 0)
        result = kNetResolvePending;
    else
        result = resolveSucceeded;
    resolveMutex.Unlock();
    return result;
}

// FUNCTION: 0x00A43B10
void CNetLayerInternal::GetResolvedAddress(unsigned int *outAddress)
{
    resolveMutex.Lock(-1);
    if (resolveFinished == 1 && resolveSucceeded == 1)
    {
        *outAddress = resolvedRecord.address;
    }
    resolveMutex.Unlock();
}

// FUNCTION: 0x00A43B50
void CNetLayerInternal::EndResolveHost()
{
    resolveMutex.Lock(-1);
    if (resolveFinished == 0 && resolveRequest)
    {
        WSACancelAsyncRequest(resolveRequest);
    }
    resolving = 0;
    resolveFinished = 0;
    resolveSucceeded = 0;
    resolveMutex.Unlock();
}

// FUNCTION: 0x00A43BA0
int CNetLayerInternal::ReceiveTcpSocket(int *socketIndex, char **buffer, int *size)
{
    if (*socketIndex < 0 || *socketIndex >= 8 || !tcpStates[*socketIndex])
        return -1;
    fd_set sockets;
    FD_ZERO(&sockets);
    if (tcpStates[*socketIndex] == 1)
    {
        FD_SET(tcpSockets[*socketIndex], &sockets);
    }
    if (select(*socketIndex + 1, &sockets, 0, 0, 0) == SOCKET_ERROR)
        return -1;
    if (FD_ISSET(tcpSockets[*socketIndex], &sockets) == 1)
    {
        int result = recv(tcpSockets[*socketIndex], *buffer, *size, 0);
        if (result == 0)
        {
            return -1;
        }
        if (result == SOCKET_ERROR)
        {
            return -1;
        }
        if (result > 0)
        {
            *size = result;
            return 1;
        }
    }
    return 0;
}

// FUNCTION: 0x00A43C80
int CNetLayerInternal::SendTcpSocket(unsigned int index, const char *data, int size)
{
    if (index < 8 && tcpStates[index] != 0)
    {
        return send(tcpSockets[index], data, size, 0) == size;
    }
    return 0;
}

// FUNCTION: 0x00A43CC0
int CNetLayerInternal::CloseTcpSocket(unsigned int index)
{
    if (index >= 8 || tcpStates[index] == 0)
    {
        return 0;
    }
    closesocket(tcpSockets[index]);
    tcpSockets[index] = INVALID_SOCKET;
    tcpStates[index] = 0;
    return 1;
}

// FUNCTION: 0x00A43D10
int CNetLayerInternal::OpenUdpSockets(int kind, unsigned int secondPort, unsigned int port, int flag)
{
    sockaddr_in address;

    openUdpFlag = flag;
    if (kind == kNetProtocolUdp && sockets[kNetUdpSocketIndex] == INVALID_SOCKET &&
        sockets[kNetUdpBroadcastSocketIndex] == INVALID_SOCKET)
    {
        sockets[kNetUdpSocketIndex] = socket(AF_INET, SOCK_DGRAM, 0);
        sockets[kNetUdpBroadcastSocketIndex] = sockets[kNetUdpSocketIndex];
        if (sockets[kNetUdpSocketIndex] != INVALID_SOCKET && sockets[kNetUdpBroadcastSocketIndex] != INVALID_SOCKET)
        {
            memset(&address, 0, sizeof(address));
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_ANY);
            address.sin_port = htons(static_cast<unsigned short>(port));
            if (bind(sockets[kNetUdpSocketIndex], (sockaddr *)&address, sizeof(address)) != SOCKET_ERROR)
            {
                BOOL broadcast;
                ReceiveUDPTask *waiter = new ReceiveUDPTask(sockets[kNetUdpSocketIndex], owner);
                if (Multithreading::ThreadManager::Get()->QueueTask(waiter, 0))
                {
                    if (port == 0)
                    {
                        int addressSize = sizeof(address);
                        if (getsockname(sockets[kNetUdpSocketIndex], (sockaddr *)&address, &addressSize) ==
                            SOCKET_ERROR)
                        {
                            CloseUdpSockets(kind);
                            return 0;
                        }
                        port = ntohs(address.sin_port);
                    }
                    broadcast = TRUE;
                    if (setsockopt(sockets[kNetUdpBroadcastSocketIndex], SOL_SOCKET, SO_BROADCAST,
                                   (const char *)&broadcast, sizeof(broadcast)) == SOCKET_ERROR)
                    {
                        CloseUdpSockets(kind);
                        return 0;
                    }
                    if (secondPort == 0)
                    {
                        sockaddr_in secondAddress;
                        int addressSize = sizeof(secondAddress);
                        if (getsockname(sockets[kNetUdpBroadcastSocketIndex], (sockaddr *)&secondAddress,
                                        &addressSize) == SOCKET_ERROR)
                        {
                            CloseUdpSockets(kind);
                            return 0;
                        }
                        secondPort = ntohs(secondAddress.sin_port);
                    }
                    udpSecondPort = secondPort;
                    udpPort = port;
                    return 1;
                }
            }
        }
        CloseUdpSockets(kind);
    }
    return 0;
}

// FUNCTION: 0x00A43F60
ECBase::ECString *CNetLayerInternal::GetEndpointAddressString(unsigned int endpointId)
{
    if (endpointId < endpointCapacity && endpointKinds[endpointId] != kNetEndpointKindNone &&
        endpointKinds[endpointId] == kNetEndpointKindUdp)
    {
        in_addr address{};
        address.s_addr = endpointRecords[endpointId].address;
        static ECBase::ECString s_text;
        s_text = ECBase::ECString(inet_ntoa(address));
        return &s_text;
    }
    return &g_emptyString;
}

// FUNCTION: 0x00A44020
ECBase::ECString *CNetLayerInternal::GetLocalHostAddressString()
{
    static ECBase::ECString s_text;
    s_text.Assign(L"");
    int started = 0;
    char hostname[256]{};
    WSADATA wsa;
    if (gethostname(hostname, sizeof(hostname) - 1) != 0)
    {
        if (WSAStartup(MAKEWORD(2, 0), &wsa) != 0)
            return &s_text;
        started = 1;
        if (gethostname(hostname, sizeof(hostname) - 1) != 0)
        {
            WSACleanup();
            return &s_text;
        }
    }
    ::dao::port::network::Address address{};
    if (::dao::port::network::resolve(hostname, address))
    {
        in_addr native{};
        native.s_addr = address;
        s_text = ECBase::ECString(inet_ntoa(native));
    }
    if (started)
        WSACleanup();
    return &s_text;
}

// FUNCTION: 0x00A44180
ECBase::ECString *CNetLayerInternal::GetLocalAddressString(int kind, unsigned int index)
{
    if (kind == kNetProtocolUdp && localAddressesFilled != 0 && index < static_cast<unsigned int>(localAddressCount))
    {
        const auto *octets = reinterpret_cast<const unsigned char *>(&localAddresses[index].address);
        static ECBase::ECString s_text;
        ECBase::ECString::Format(&s_text, L"%d.%d.%d.%d", octets[0], octets[1], octets[2], octets[3]);
        return &s_text;
    }
    return &g_emptyString;
}

// FUNCTION: 0x00A44270
void CNetLayerInternal::BeginResolveHost(const ECBase::ECString &host)
{
    resolveMutex.Lock(-1);
    resolvedRecord = {};
    resolving = 1;
    resolveFinished = 0;
    resolveSucceeded = 0;
    ECBase::PoolCharString hostName = host.ToNarrow();
    if ((*hostName.c_str() >= 'A' && *hostName.c_str() <= 'Z') ||
        (*hostName.c_str() >= 'a' && *hostName.c_str() <= 'z'))
    {
        AddressTranslationTask *waiter = new AddressTranslationTask(owner, hostName);
        if (!Multithreading::ThreadManager::Get()->QueueTask(waiter, 0))
            resolving = 0;
    }
    else
    {
        u_long addr = inet_addr(hostName.c_str());
        resolveSucceeded = 1;
        resolveFinished = 1;
        resolvedRecord = {};
        resolvedRecord.address = addr;
    }
    resolveMutex.Unlock();
}

namespace Network
{
// FUNCTION: 0x00A44410
void __cdecl FormatLastWinSockError()
{
    ECBase::ECString text("No Error");
    int error = WSAGetLastError();
    switch (error)
    {
    case WSAEINTR:
        text = "WSAEINTR";
        break;
    case WSAEBADF:
        text = "WSAEBADF";
        break;
    case WSAEACCES:
        text = "WSAEACCES";
        break;
    case WSAEFAULT:
        text = "WSAEFAULT";
        break;
    case WSAEINVAL:
        text = "WSAEINVAL";
        break;
    case WSAEMFILE:
        text = "WSAEMFILE";
        break;
    case WSAEWOULDBLOCK:
        text = "WSAEWOULDBLOCK";
        break;
    case WSAEINPROGRESS:
        text = "WSAEINPROGRESS";
        break;
    case WSAEALREADY:
        text = "WSAEALREADY";
        break;
    case WSAENOTSOCK:
        text = "WSAENOTSOCK";
        break;
    case WSAEDESTADDRREQ:
        text = "WSAEDESTADDRREQ";
        break;
    case WSAEMSGSIZE:
        text = "WSAEMSGSIZE";
        break;
    case WSAEPROTOTYPE:
        text = "WSAEPROTOTYPE";
        break;
    case WSAENOPROTOOPT:
        text = "WSAENOPROTOOPT";
        break;
    case WSAEPROTONOSUPPORT:
        text = "WSAEPROTONOSUPPORT";
        break;
    case WSAESOCKTNOSUPPORT:
        text = "WSAESOCKTNOSUPPORT";
        break;
    case WSAEOPNOTSUPP:
        text = "WSAEOPNOTSUPP";
        break;
    case WSAEPFNOSUPPORT:
        text = "WSAEPFNOSUPPORT";
        break;
    case WSAEAFNOSUPPORT:
        text = "WSAEAFNOSUPPORT";
        break;
    case WSAEADDRINUSE:
        text = "WSAEADDRINUSE";
        break;
    case WSAEADDRNOTAVAIL:
        text = "WSAEADDRNOTAVAIL";
        break;
    case WSAENETDOWN:
        text = "WSAENETDOWN";
        break;
    case WSAENETUNREACH:
        text = "WSAENETUNREACH";
        break;
    case WSAENETRESET:
        text = "WSAENETRESET";
        break;
    case WSAECONNABORTED:
        text = "WSAECONNABORTED";
        break;
    case WSAECONNRESET:
        text = "WSAECONNRESET";
        break;
    case WSAENOBUFS:
        text = "WSAENOBUFS";
        break;
    case WSAEISCONN:
        text = "WSAEISCONN";
        break;
    case WSAENOTCONN:
        text = "WSAENOTCONN";
        break;
    case WSAESHUTDOWN:
        text = "WSAESHUTDOWN";
        break;
    case WSAETOOMANYREFS:
        text = "WSAETOOMANYREFS";
        break;
    case WSAETIMEDOUT:
        text = "WSAETIMEDOUT";
        break;
    case WSAECONNREFUSED:
        text = "WSAECONNREFUSED";
        break;
    case WSAELOOP:
        text = "WSAELOOP";
        break;
    case WSAENAMETOOLONG:
        text = "WSAENAMETOOLONG";
        break;
    case WSAEHOSTDOWN:
        text = "WSAEHOSTDOWN";
        break;
    case WSAEHOSTUNREACH:
        text = "WSAEHOSTUNREACH";
        break;
    case WSAENOTEMPTY:
        text = "WSAENOTEMPTY";
        break;
    case WSAEPROCLIM:
        text = "WSAEPROCLIM";
        break;
    case WSAEUSERS:
        text = "WSAEUSERS";
        break;
    case WSAEDQUOT:
        text = "WSAEDQUOT";
        break;
    case WSAESTALE:
        text = "WSAESTALE";
        break;
    case WSAEREMOTE:
        text = "WSAEREMOTE";
        break;
    case WSASYSNOTREADY:
        text = "WSASYSNOTREADY";
        break;
    case WSAVERNOTSUPPORTED:
        text = "WSAVERNOTSUPPORTED";
        break;
    case WSANOTINITIALISED:
        text = "WSANOTINITIALISED";
        break;
    case WSAEDISCON:
        text = "WSAEDISCON";
        break;
    case WSAENOMORE:
        text = "WSAENOMORE";
        break;
    case WSAECANCELLED:
        text = "WSAECANCELLED";
        break;
    case WSAEINVALIDPROCTABLE:
        text = "WSAEINVALIDPROCTABLE";
        break;
    case WSAEINVALIDPROVIDER:
        text = "WSAEINVALIDPROVIDER";
        break;
    case WSAEPROVIDERFAILEDINIT:
        text = "WSAEPROVIDERFAILEDINIT";
        break;
    case WSASYSCALLFAILURE:
        text = "WSASYSCALLFAILURE";
        break;
    case WSASERVICE_NOT_FOUND:
        text = "WSASERVICE_NOT_FOUND";
        break;
    case WSATYPE_NOT_FOUND:
        text = "WSATYPE_NOT_FOUND";
        break;
    case WSA_E_NO_MORE:
        text = "WSA_E_NO_MORE";
        break;
    case WSA_E_CANCELLED:
        text = "WSA_E_CANCELLED";
        break;
    case WSAEREFUSED:
        text = "WSAEREFUSED";
        break;
    }
    ECBase::ECString::Format(&text, L"WinSockError: %i (%ls)", error, text.c_str());
}

} // namespace Network

// FUNCTION: 0x00A45320
int CNetLayerInternal::ConnectTcpSocket(unsigned int index, const ECBase::ECString *host, int port)
{
    if (index >= 8 || tcpStates[index] == 1)
    {
        return 0;
    }
    ::dao::port::network::Address address{};
    if (!::dao::port::network::resolve(host->ToNarrow().c_str(), address))
    {
        return 0;
    }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
    {
        return 0;
    }
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = address;
    sa.sin_port = htons(static_cast<u_short>(port));
    int c = connect(s, (sockaddr *)&sa, sizeof(sa));
    if (c == SOCKET_ERROR)
    {
        closesocket(s);
        return 0;
    }
    tcpSockets[index] = s;
    tcpStates[index] = 1;
    return 1;
}

// FUNCTION: 0x00A45440
void CNetLayerInternal::SetResolvedHost(const ::dao::port::network::Address *resolved)
{
    resolveMutex.Lock(-1);
    resolveFinished = 1;
    if (resolved)
    {
        resolveSucceeded = 1;
        resolvedRecord = {};
        resolvedRecord.address = *resolved;
        resolveMutex.Unlock();
        return;
    }
    resolveSucceeded = 0;
    Network::FormatLastWinSockError();
    resolveMutex.Unlock();
}

SOCKET CNetLayerInternal::GetUdpSocket()
{
    return sockets[3];
}

// CNetLayerInternal / CNetLayerWindow timeout and sequence constants (GOG .rdata 0x00B58E7C..0x00B58EB3, 56 B).
// Defined after the methods above so VC8 keeps loading kNetInvalidBufferId from .rdata rather than folding it.
extern const unsigned int DAT_00B58E7C = 0x0000FFFFU;
extern const unsigned int DAT_00B58E80 = 16U;
extern const unsigned int DAT_00B58E84 = 0xFFFFDFFFU;
extern const unsigned int DAT_00B58E88 = 3500U;
extern const unsigned int DAT_00B58E8C = 2000U;
extern const unsigned int DAT_00B58E90 = 500U;
extern const unsigned int DAT_00B58E94 = 150U;
extern const unsigned int DAT_00B58E98 = 300U;
extern const unsigned int DAT_00B58E9C = 60000U;
extern const unsigned int DAT_00B58EA0 = 2U;
extern const unsigned int DAT_00B58EA4 = 100U;
extern const unsigned short kNetInvalidBufferId = 0xFFFF;
extern const unsigned char DAT_00B58EAA = 0xFF;
extern const unsigned int DAT_00B58EAC = 256U;
extern const unsigned int DAT_00B58EB0 = 64U;
