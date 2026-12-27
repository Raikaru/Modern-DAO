#pragma once
#include "Port/PoolProvider.h"
#include <cstring>
#include "Port/MachineProvider.h"
#include "Port/Time.h"

static bool poolContract()
{
    namespace memory = dao::port::memory;
    void *region = nullptr;
    {
        memory::Reservation reservation;
        EXPECT(reservation);
        EXPECT(!reservation.reserve(0));
        region = reservation.reserve(256);
        EXPECT(region);
        reservation.unlock();
        EXPECT(!reservation.reserve(8));
        reservation.unlock();
    }
    std::memset(region, 1, 256);
    memory::release(region);
    memory::release(nullptr);
    std::uint64_t a = 0, b = 0;
    EXPECT(dao::port::Time::counter(a) && dao::port::Time::counter(b) && b >= a);
    const auto ports = dao::port::machine::ports();
    EXPECT(ports.hasTcp || !ports.tcp);
    EXPECT(ports.hasUdp || !ports.udp);
    EXPECT(dao::port::machine::language().size() <= 128);
    return true;
}
