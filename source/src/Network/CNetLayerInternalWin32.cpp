// The original translation unit of CNetLayerInternal Win32/WinSock methods + WinSockError (0x00A43760..0x00A454D0).

#include "PCH/CorePCH.h"
#include "Port/NetworkProvider.h"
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

extern const unsigned char kNetEndpointKindUdp;

namespace gameNet = dao::port::network;
namespace transport = dao::port::network::transport;

// Both worker tasks include only the value types and these two entry points.
// Keep all socket headers inside the provider chosen for this unit.
int gameNet::waitForInput(Socket socket, int microseconds)
{
    return transport::readable(socket, microseconds);
}

bool gameNet::resolve(const char *name, Address &address)
{
    return transport::lookup(name, address);
}

static void FormatAddress(ECBase::ECString &text, gameNet::Address address)
{
    const auto *bytes = reinterpret_cast<const unsigned char *>(&address);
    ECBase::ECString::Format(&text, L"%d.%d.%d.%d", bytes[0], bytes[1], bytes[2], bytes[3]);
}

// FUNCTION: 0x00A40920
int CNetLayerInternal::SendDatagram(int endpointId, const void *data, unsigned int size, int kind, unsigned short port)
{
    const auto socket = sockets[kNetUdpBroadcastSocketIndex];
    if (endpointId == -1 && kind == kNetProtocolUdp)
        return transport::sendDatagram(socket, {transport::broadcast(), port}, data, size);
    if (static_cast<unsigned>(endpointId) < endpointCapacity && endpointKinds[endpointId] == kNetEndpointKindUdp)
        return transport::sendDatagram(socket, endpointRecords[endpointId], data, size);
    return 0;
}

// FUNCTION: 0x00A43760
CNetLayerInternal::~CNetLayerInternal()
{
    CloseUdpSockets(kNetProtocolUdp);
    for (unsigned int i = 0; i < kNetSocketCount; ++i)
    {
        CloseTcpSocket(i);
        transport::release(sockets[i]);
        sockets[i] = gameNet::invalid;
    }
    ReleaseTables();
    if (networkStarted)
        transport::stop();
}

// FUNCTION: 0x00A43810
int CNetLayerInternal::CloseUdpSockets(int kind)
{
    if (kind != kNetProtocolUdp)
        return 0;
    const auto udp = sockets[kNetUdpSocketIndex];
    const auto broadcast = sockets[kNetUdpBroadcastSocketIndex];
    sockets[kNetUdpSocketIndex] = sockets[kNetUdpBroadcastSocketIndex] = gameNet::invalid;
    transport::release(udp);
    if (broadcast != udp)
        transport::release(broadcast);
    return 1;
}

// FUNCTION: 0x00A43880
void CNetLayerInternal::StartNetwork()
{
    networkStarted = transport::start();
}

// FUNCTION: 0x00A43900
int CNetLayerInternal::ReceiveDatagram(int kind, gameNet::Socket socket, int unused, int consume)
{
    char data[960];
    if (kind != kNetProtocolUdp || kNetMaxFrameSize > sizeof(data))
        return 0;
    gameNet::Endpoint sender{};
    const int size = transport::receiveDatagram(socket, data, kNetMaxFrameSize, consume != 0, sender);
    if (size < 0)
        return 0;
    const auto endpointId = FindOrAddEndpoint(kind, &sender.address, nullptr, sender.port);
    if (endpointId != kNetInvalidEndpointId)
        QueueReceivedDatagram(data, size, endpointId);
    return 0;
}

// FUNCTION: 0x00A439E0
int CNetLayerInternal::FillLocalAddressList(int kind)
{
    if (kind == kNetProtocolUdp)
    {
        localAddressCount = 1;
        localAddresses[0] = {transport::loopback(), 0};
        transport::localAddresses([&](gameNet::Address address) {
            localAddresses[localAddressCount++] = {address, 0};
            return localAddressCount < 128;
        });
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
    // Resolution runs on an engine worker. Discard a late completion
    // instead of trying to cancel a native asynchronous request.
    resolveRequest = nullptr;
    resolving = 0;
    resolveFinished = 0;
    resolveSucceeded = 0;
    resolveMutex.Unlock();
}

// FUNCTION: 0x00A43BA0
int CNetLayerInternal::ReceiveTcpSocket(int *socketIndex, char **buffer, int *size)
{
    if (!socketIndex || !buffer || !size || static_cast<unsigned>(*socketIndex) >= kNetSocketCount ||
        tcpStates[*socketIndex] != 1)
        return -1;
    const int received = transport::receiveStream(tcpSockets[*socketIndex], *buffer, *size);
    if (received <= 0)
        return -1;
    *size = received;
    return 1;
}

// FUNCTION: 0x00A43C80
int CNetLayerInternal::SendTcpSocket(unsigned int index, const char *data, int size)
{
    return index < kNetSocketCount && tcpStates[index] && transport::sendStream(tcpSockets[index], data, size);
}

// FUNCTION: 0x00A43CC0
int CNetLayerInternal::CloseTcpSocket(unsigned int index)
{
    if (index >= kNetSocketCount || !tcpStates[index])
        return 0;
    transport::release(tcpSockets[index]);
    tcpSockets[index] = gameNet::invalid;
    tcpStates[index] = 0;
    return 1;
}

// FUNCTION: 0x00A43D10
int CNetLayerInternal::OpenUdpSockets(int kind, unsigned int secondPort, unsigned int port, int flag)
{
    openUdpFlag = flag;
    if (kind != kNetProtocolUdp || sockets[kNetUdpSocketIndex] != gameNet::invalid ||
        sockets[kNetUdpBroadcastSocketIndex] != gameNet::invalid)
        return 0;

    // Both slots share one socket. Configure it completely before a receive
    // task can see it, including discovery of any automatically chosen port.
    const auto socket = transport::bindDatagram({0, static_cast<unsigned short>(port)}, true);
    if (socket == gameNet::invalid)
        return 0;
    gameNet::Endpoint bound{};
    if ((!port || !secondPort) && !transport::boundEndpoint(socket, bound))
    {
        transport::release(socket);
        return 0;
    }
    sockets[kNetUdpSocketIndex] = sockets[kNetUdpBroadcastSocketIndex] = socket;
    udpPort = port ? port : bound.port;
    udpSecondPort = secondPort ? secondPort : bound.port;
    auto *waiter = new ReceiveUDPTask(socket, owner);
    if (!Multithreading::ThreadManager::Get()->QueueTask(waiter, nullptr))
    {
        delete waiter;
        CloseUdpSockets(kind);
        return 0;
    }
    return 1;
}

// FUNCTION: 0x00A43F60
ECBase::ECString *CNetLayerInternal::GetEndpointAddressString(unsigned int endpointId)
{
    if (endpointId >= endpointCapacity || endpointKinds[endpointId] != kNetEndpointKindUdp)
        return &g_emptyString;
    static ECBase::ECString text;
    FormatAddress(text, endpointRecords[endpointId].address);
    return &text;
}

// FUNCTION: 0x00A44020
ECBase::ECString *CNetLayerInternal::GetLocalHostAddressString()
{
    static ECBase::ECString text;
    text.Assign(L"");
    gameNet::Address address{};
    if (transport::localAddress(address))
        FormatAddress(text, address);
    return &text;
}

// FUNCTION: 0x00A44180
ECBase::ECString *CNetLayerInternal::GetLocalAddressString(int kind, unsigned int index)
{
    if (kind != kNetProtocolUdp || !localAddressesFilled || index >= static_cast<unsigned>(localAddressCount))
        return &g_emptyString;
    static ECBase::ECString text;
    FormatAddress(text, localAddresses[index].address);
    return &text;
}

// FUNCTION: 0x00A44270
void CNetLayerInternal::BeginResolveHost(const ECBase::ECString &host)
{
    resolveMutex.Lock(-1);
    resolvedRecord = {};
    resolveRequest = nullptr;
    resolving = 1;
    resolveFinished = 0;
    resolveSucceeded = 0;
    ECBase::PoolCharString hostName = host.ToNarrow();
    if ((*hostName.c_str() >= 'A' && *hostName.c_str() <= 'Z') ||
        (*hostName.c_str() >= 'a' && *hostName.c_str() <= 'z'))
    {
        AddressTranslationTask *waiter = new AddressTranslationTask(owner, hostName);
        resolveRequest = waiter;
        if (!Multithreading::ThreadManager::Get()->QueueTask(waiter, nullptr))
        {
            resolveRequest = nullptr;
            resolving = 0;
            delete waiter;
        }
    }
    else
    {
        const auto addr = transport::numeric(hostName.c_str());
        resolveSucceeded = 1;
        resolveFinished = 1;
        resolvedRecord = {};
        resolvedRecord.address = addr;
    }
    resolveMutex.Unlock();
}

// FUNCTION: 0x00A45320
int CNetLayerInternal::ConnectTcpSocket(unsigned int index, const ECBase::ECString *host, int port)
{
    if (!host || index >= kNetSocketCount || tcpStates[index] == 1)
        return 0;
    gameNet::Address address{};
    if (!gameNet::resolve(host->ToNarrow().c_str(), address))
        return 0;
    const auto socket = transport::connectStream({address, static_cast<unsigned short>(port)});
    if (socket == gameNet::invalid)
        return 0;
    tcpSockets[index] = socket;
    tcpStates[index] = 1;
    return 1;
}

// FUNCTION: 0x00A45440
void CNetLayerInternal::SetResolvedHost(const AddressTranslationTask *task, const ::dao::port::network::Address *resolved)
{
    resolveMutex.Lock(-1);
    if (task && task == resolveRequest)
    {
        resolveRequest = nullptr;
        resolveFinished = 1;
        resolveSucceeded = resolved != nullptr;
        resolvedRecord = {};
        if (resolved)
            resolvedRecord.address = *resolved;
    }
    resolveMutex.Unlock();
}

gameNet::Socket CNetLayerInternal::GetUdpSocket()
{
    return sockets[kNetUdpBroadcastSocketIndex];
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
