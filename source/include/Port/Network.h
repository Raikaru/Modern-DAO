#pragma once
#include <cstdint>
#include <cstring>

namespace dao { namespace port { namespace network {
// Handles can be pointer-sized, even though IPv4 addresses and on-disk
// endpoint IDs are always 32 bits. Keep the address in wire byte order.
// Ports in the game tables are in host order.
using Socket = std::uintptr_t;
constexpr Socket invalid = static_cast<Socket>(-1);
using Address = std::uint32_t;
struct Endpoint
{
    Address address;
    std::uint16_t port;
};

inline bool parseEndpoint(const char *text, Endpoint &out)
{
    if (!text)
        return false;
    unsigned char octets[4]{};
    unsigned port = 0;
    for (int part = 0; part < 5; ++part)
    {
        if (*text < '0' || *text > '9')
            return false;
        unsigned value = 0;
        const unsigned limit = part < 4 ? 255 : 65535;
        do
        {
            value = value * 10 + (*text++ - '0');
            if (value > limit)
                return false;
        } while (*text >= '0' && *text <= '9');
        if (part < 4)
        {
            octets[part] = static_cast<unsigned char>(value);
            if (*text++ != (part == 3 ? ':' : '.'))
                return false;
        }
        else
            port = value;
    }
    if (*text)
        return false;
    std::memcpy(&out.address, octets, sizeof(octets));
    out.port = static_cast<std::uint16_t>(port);
    return true;
}

// Defined by the platform network implementation. Wait returns zero when
// the frame budget expires. A negative result stops the receive task.
int waitForInput(Socket socket, int microseconds);
bool resolve(const char *name, Address &address);
}}} // namespace dao::port::network
