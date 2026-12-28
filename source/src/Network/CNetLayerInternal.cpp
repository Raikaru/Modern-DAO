// The original translation unit of CNetLayerInternal + ReceiveUDPTask + AddressTranslationTask
// (0x00A40740..0x00A417B0).

#include "PCH/CorePCH.h"
#include "ReceiveUDPTask.h"
#include "AddressTranslationTask.h"
#include "ECBase/ECString.h"
#include "Multithreading/ThreadManager.h"
#include "CNetLayerInternal.h"
#include <stddef.h>
#include "EC/ITimer.h"
#include "Multithreading/Task.h"
#include "EngineServices.h"
#include "RandomGenerator.h"
#include "CClientExoApp.h"
#include "CNetLayer.h"
#include "dao_x87.h"
#include "INetLayer.h"
#include "Port/Time.h"

extern const unsigned short kNetInvalidBufferId;

extern int g_udpProtocolKind;

// FUNCTION: 0x00A40740
CNetLayerInternal::CNetLayerInternal(CClientExoApp *owner) : endpointMutex(true, 0), resolveMutex(true, 0)
{
    endpointCapacity = 8;
    this->owner = owner;

    endpointHighWater = 0;
    localAddressesFilled = 0;
    localAddressCount = 0;

    for (int i = 0; i < 8; ++i)
    {
        sockets[i] = tcpSockets[i] = ::dao::port::network::invalid;
        tcpStates[i] = 0;
    }

    endpointKinds = new unsigned char[endpointCapacity];
    endpointLastSeenTicks = new unsigned int[endpointCapacity];
    endpointPins = new unsigned int[endpointCapacity];
    endpointRecords = new ::dao::port::network::Endpoint[endpointCapacity];
    unsigned int i = 0;
    if (i < endpointCapacity)
    {
        do
        {
            endpointKinds[i] = 0;
            endpointLastSeenTicks[i] = 0;
            endpointPins[i] = 0;
            endpointRecords[i] = {};
            ++i;
        } while (i < endpointCapacity);
    }
    endpointHighWater = 0;
    StartNetwork();
    bufferPool = new CNetLayerBufferPool();
    reading = 0;
    readCurrentId = kNetInvalidBufferId;
    readNextId = kNetInvalidBufferId;
    openUdpFlag = -1;
}

// FUNCTION: 0x00A408E0
int CNetLayerInternal::IsSocketOpen(int kind)
{
    if (kind != 1 || sockets[1] == ::dao::port::network::invalid)
        return 0;
    return 1;
}

// FUNCTION: 0x00A40900
unsigned int CNetLayerInternal::GetBoundPort(int kind)
{
    unsigned int result = 0xffffffff;
    if (kind == 1 && sockets[1] != ::dao::port::network::invalid)
    {
        result = udpPort;
    }
    return result;
}

// FUNCTION: 0x00A40A30
int CNetLayerInternal::BeginReadDatagrams()
{
    reading = 1;
    bufferPool->Lock();
    readCurrentId = bufferPool->GetFirstUsedId(1);
    readNextId = kNetInvalidBufferId;
    return 1;
}

// FUNCTION: 0x00A40A70
int CNetLayerInternal::ReadNextDatagram(unsigned int *outSender, void **outData, unsigned int *outSize)
{
    int result = bufferPool->GetData(readCurrentId, outData, outSize, outSender, &readNextId, reading);
    if (result == 1)
    {
        bufferPool->Unlock();
    }
    return result;
}

// FUNCTION: 0x00A40AC0
int CNetLayerInternal::AdvanceDatagramRead()
{
    bufferPool->Lock();
    bufferPool->ChangeRefCount(readCurrentId, -1, reading);
    readCurrentId = readNextId;
    return 1;
}

// FUNCTION: 0x00A40B00
int CNetLayerInternal::EndReadDatagrams()
{
    reading = 0;
    readCurrentId = kNetInvalidBufferId;
    readNextId = kNetInvalidBufferId;
    bufferPool->Unlock();
    return 1;
}

// FUNCTION: 0x00A40B40
int CNetLayerInternal::ParseAddressString(const char *text, int *outKind, unsigned int *outAddress, void *unused,
                                          unsigned long *outPort)
{
    ::dao::port::network::Endpoint parsed{};
    if (!::dao::port::network::parseEndpoint(text, parsed))
        return 0;
    *outKind = 1;
    *outAddress = parsed.address;
    *outPort = parsed.port;
    return 1;
}

// FUNCTION: 0x00A40C00
int CNetLayerInternal::FindOrAddEndpoint(int kind, const void *address, void *unused, unsigned int port)
{
    const unsigned int noEndpoint = static_cast<unsigned int>(-3);
    unsigned int index;
    unsigned int slot = noEndpoint;
    Multithreading::Mutex *mutex = &endpointMutex;

    mutex->Lock(-1);
    index = 0;
    do
    {
        if (slot == noEndpoint && endpointKinds[index] == 0)
            slot = index;

        if (endpointKinds[index] == 1 && kind == 1)
        {
            int comparison = memcmp(address, &endpointRecords[index].address, sizeof(endpointRecords->address));
            if (comparison == 0 && port == endpointRecords[index].port)
            {
                mutex->Unlock();
                return index;
            }
        }
        ++index;
    } while (index <= endpointHighWater);

    if (slot == noEndpoint)
    {
        unsigned int capacity = endpointCapacity + 4;
        unsigned char *kinds = new unsigned char[capacity];
        unsigned int *ticks = new unsigned int[capacity];
        unsigned int *pins = new unsigned int[capacity];
        ::dao::port::network::Endpoint *records = new ::dao::port::network::Endpoint[capacity];

        memcpy(kinds, endpointKinds, endpointCapacity);
        memcpy(ticks, endpointLastSeenTicks, endpointCapacity * sizeof(*ticks));
        memcpy(pins, endpointPins, endpointCapacity * sizeof(*pins));
        memcpy(records, endpointRecords, endpointCapacity * sizeof(*records));

        slot = endpointCapacity;
        if (slot < capacity)
        {
            ::dao::port::network::Endpoint *record = records + slot;
            do
            {
                kinds[slot] = 0;
                ticks[slot] = 0;
                pins[slot] = 0;
                *record = ::dao::port::network::Endpoint();
                ++slot;
                ++record;
            } while (slot < capacity);
        }

        delete[] endpointKinds;
        endpointKinds = kinds;
        delete[] endpointLastSeenTicks;
        endpointLastSeenTicks = ticks;
        delete[] endpointPins;
        endpointPins = pins;
        delete[] endpointRecords;
        slot = endpointCapacity;
        endpointRecords = records;
        endpointCapacity = capacity;
    }

    if (slot != noEndpoint)
    {
        if (kind == 1)
        {
            endpointKinds[slot] = 1;
            memcpy(&endpointRecords[slot].address, address, sizeof(endpointRecords->address));
            endpointRecords[slot].port = static_cast<unsigned short>(port);
        }
        for (unsigned int i = slot; i < endpointCapacity; ++i)
        {
            if (endpointHighWater < i)
                endpointHighWater = i;
            if (endpointKinds[i] == 0)
                break;
        }
        mutex->Unlock();
        return slot;
    }

    mutex->Unlock();
    return -3;
}

// FUNCTION: 0x00A40F10
int CNetLayerInternal::GetEndpointPort(unsigned int endpointId)
{
    if (endpointId < endpointCapacity)
    {
        return endpointRecords[endpointId].port;
    }
    return -1;
}

// FUNCTION: 0x00A40F30
int CNetLayerInternal::GetEndpointAddress(unsigned int endpointId, int *outKind, unsigned int **outAddress, int unused,
                                          unsigned int *outPort)
{
    if (endpointId < endpointCapacity && endpointKinds[endpointId] != 0 && endpointKinds[endpointId] == 1)
    {
        *outKind = 1;
        **outAddress = endpointRecords[endpointId].address;
        *outPort = endpointRecords[endpointId].port;
        return 1;
    }
    return 0;
}

// FUNCTION: 0x00A40F90
int CNetLayerInternal::IsLocalAddress(int kind, const ::dao::port::network::Address &address, int unused)
{
    if (kind == 1)
    {
        if (!localAddressesFilled)
        {
            FillLocalAddressList(1);
            if (!localAddressesFilled)
                return 0;
        }
        for (int i = 0; i < localAddressCount; ++i)
        {
            if (address == localAddresses[i].address)
                return 1;
        }
    }
    return 0;
}

// FUNCTION: 0x00A41080
int CNetLayerInternal::GetLocalAddressCount(int kind)
{
    if (kind == 1)
    {
        if (localAddressesFilled == 0)
        {
            FillLocalAddressList(1);
            if (localAddressesFilled == 0)
                return 0;
        }
        return localAddressCount;
    }
    return 0;
}

// FUNCTION: 0x00A410B0
int CNetLayerInternal::TouchEndpoint(unsigned int endpointId)
{
    if (endpointId < endpointCapacity && endpointKinds[endpointId] != 0)
    {
        endpointLastSeenTicks[endpointId] = ::dao::port::Time::ticks();
        return 1;
    }
    return 0;
}

// FUNCTION: 0x00A410F0
void CNetLayerInternal::ClearEndpointPins()
{
    for (unsigned int i = 0; i < endpointCapacity; ++i)
        endpointPins[i] = 0;
}

// FUNCTION: 0x00A41120
int CNetLayerInternal::SetEndpointPin(unsigned int endpointId, int pinned)
{
    if (endpointId < endpointCapacity)
    {
        if (endpointKinds[endpointId] != 0 && pinned == 1)
        {
            endpointPins[endpointId] = 1;
            return 1;
        }
        if (pinned == 0)
        {
            endpointPins[endpointId] = 0;
            return 1;
        }
    }
    return 0;
}

// FUNCTION: 0x00A41170
void CNetLayerInternal::PurgeIdleEndpoints(unsigned int idleSeconds)
{
    unsigned int limit = idleSeconds * 1000;
    unsigned int i = 0;
    if (endpointCapacity > 0)
    {
        do
        {
            if (endpointKinds[i] != 0 && endpointPins[i] == 0 && ::dao::port::Time::ticks() - endpointLastSeenTicks[i] >= limit)
            {
                endpointKinds[i] = 0;
                endpointLastSeenTicks[i] = 0;
                memset(endpointRecords + i, 0, sizeof(::dao::port::network::Endpoint));
            }
            ++i;
        } while (i < endpointCapacity);
    }
}

// FUNCTION: 0x00A411F0
ReceiveUDPTask::ReceiveUDPTask(::dao::port::network::Socket udpSocket, CClientExoApp *owner) : Multithreading::Task(4)
{
    receiveTimer = new EC::ITimer();
    this->udpSocket = udpSocket;
    this->owner = owner;
}

// FUNCTION: 0x00A41280
ReceiveUDPTask::~ReceiveUDPTask()
{
    delete receiveTimer;
}

// FUNCTION: 0x00A412E0
int ReceiveUDPTask::Execute(float timeBudget)
{
    if (Multithreading::ThreadManager::Get()->IsShuttingDown())
    {
        return 4;
    }

    EC::ITimer *timer = receiveTimer;
    timer->Update(0.0f);

    CNetLayer *net = owner->netLayer;
    int result;
    if (net != 0)
    {
        int ready;
        int remaining = DAO_FloatToInt(static_cast<float>(timeBudget * 1000000.0));
        do
        {
            ready = ::dao::port::network::waitForInput(udpSocket, remaining);
            if (ready > 0)
            {
                EngineServices::GetRandomGenerator()->AddTimingEntropy();
                net->ReceiveDatagram(g_udpProtocolKind, udpSocket, 0, 1);
            }
            remaining -= DAO_FloatToInt((float)(receiveTimer->SinceUpdate() * 1000000.0));
        } while (ready > 0 && remaining > 0);

        if (ready >= 0)
        {
            result = 2;
        }
        else
        {
            result = 4;
        }
    }
    else
    {
        result = 5;
    }

    if (result == 4 || result == 5)
    {
        delete this;
    }
    return result;
}

// FUNCTION: 0x00A41410
void CNetLayerInternal::ReleaseTables()
{
    delete bufferPool;
    delete[] endpointKinds;
    delete[] endpointLastSeenTicks;
    delete[] endpointPins;
    delete[] endpointRecords;
    bufferPool = nullptr;
    endpointKinds = nullptr;
    endpointLastSeenTicks = endpointPins = nullptr;
    endpointRecords = nullptr;
    endpointHighWater = 0;
}

// FUNCTION: 0x00A41480
void CNetLayerInternal::QueueReceivedDatagram(const void *data, int size, unsigned int endpointId)
{
    bufferPool->Lock();
    TouchEndpoint(endpointId);
    unsigned short id = bufferPool->AllocateId(1);
    if (id != kNetInvalidBufferId)
    {
        int r = bufferPool->SetData(id, data, size, endpointId, false, 1);
        if (r == 1)
        {
            bufferPool->ChangeRefCount(id, 1, 1);
        }
    }
    bufferPool->Unlock();
}

// FUNCTION: 0x00A41500
int CNetLayerInternal::IsEndpointAddressLocal(unsigned int endpointId)
{
    if (endpointId < endpointCapacity && endpointKinds[endpointId] != 0 && endpointKinds[endpointId] == 1)
    {
        return IsLocalAddress(1, endpointRecords[endpointId].address, 0);
    }
    return 0;
}

// FUNCTION: 0x00A41560
int AddressTranslationTask::Execute(float unused)
{
    INetLayer *obj = holder18->netLayer;
    ::dao::port::network::Address address{};
    const bool found = ::dao::port::network::resolve(hostName.c_str(), address);
    int result;
    if (obj != 0)
    {
        obj->SetResolvedHost(this, found ? &address : nullptr);
        result = 3;
    }
    else
    {
        result = 5;
    }
    delete this;
    return result;
}

// FUNCTION: 0x00A415C0
AddressTranslationTask::AddressTranslationTask(CClientExoApp *owner, const ECBase::PoolCharString &name)
    : Multithreading::Task(4)
{
    holder18 = owner;
    hostName.assign(name, 0, 0xffffffff);
}

// CNetLayerInternal socket, endpoint, and framing constants (GOG .rdata 0x00B58DE0..0x00B58E37, 88 B).
// Defined after the methods above so VC8 keeps loading them from .rdata rather than folding them.
extern const unsigned int kNetSocketCount = 8U;

extern const int kNetUdpSocketIndex = 1;

extern const int kNetUdpBroadcastSocketIndex = 3;

extern const int DAT_00B58DEC = 4;

extern const unsigned char kNetEndpointKindNone = 0;

extern const unsigned char kNetEndpointKindUdp = 1;

extern const unsigned int kNetInvalidEndpointId = 0xFFFFFFFDU;

extern const int DAT_00B58DF8 = -1;

extern const unsigned int kNetMaxRefCount = 0x400U;

extern const int kNetProtocolUdp = 1;

extern const int DAT_00B58E04 = 8;

extern const unsigned int kNetMaxFrameSize = 0x3C0U;

extern const unsigned int kNetFrameFlushSize = 512;

extern const unsigned int kNetFrameHeaderSize = 0xCU;

extern const unsigned int kNetFrameChecksumStart = 3U;

extern const unsigned int kNetFrameTypeData = 0U;

extern const unsigned int kNetFrameTypeAck = 1U;

extern const unsigned int kNetFrameTypeNak = 2U;

extern const unsigned int DAT_00B58E24 = 900U;

extern const int DAT_00B58E28 = -1;

extern const int kNetResolvePending = 2;

extern const int DAT_00B58E30 = 0;

extern const int DAT_00B58E34 = 1;
