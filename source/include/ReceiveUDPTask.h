#pragma once
#include "Port/Network.h"
// sizeof 0x24; 0 virtual slots of its own, 2 overrides.
#include "Multithreading/Task.h"
#include <stddef.h>
class CClientExoApp;
namespace EC
{
class ITimer;
}

class ReceiveUDPTask : public Multithreading::Task
{
  public:
    virtual ~ReceiveUDPTask();                                    // override slot 0, 0x00A41540
    virtual int Execute(float dt);                                // override slot 2, 0x00A412E0
    ReceiveUDPTask(::dao::port::network::Socket udpSocket, CClientExoApp *owner);       // 0x00A411F0

    EC::ITimer *receiveTimer; // +0x18
    CClientExoApp *owner;     // +0x1C
    ::dao::port::network::Socket udpSocket;         // +0x20
};
