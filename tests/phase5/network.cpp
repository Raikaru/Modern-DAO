// Exercise the same transport used by the game. All test endpoints are
// loopback addresses with ports assigned by the local OS.
#include "Port/NetworkProvider.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (false)

namespace net = dao::port::network;
namespace io = net::transport;

static net::Endpoint local(net::Socket socket)
{
    net::Endpoint bound{};
    CHECK(io::boundEndpoint(socket, bound));
    CHECK(bound.address == io::loopback() && bound.port != 0);
    return bound;
}

static void udp()
{
    const auto a = io::bindDatagram({io::loopback(), 0}, true);
    const auto b = io::bindDatagram({io::loopback(), 0}, false);
    CHECK(a != net::invalid && b != net::invalid);
    const auto origin = local(a);
    const auto destination = local(b);
    CHECK(origin.port != destination.port);
    CHECK(io::readable(b, 0) == 0 && io::readable(b, 1200) == 0);
    CHECK(io::readable(a, -1) < 0 && io::readable(net::invalid, 0) < 0);

    // 960 is the largest frame the game accepts. Peeking must leave
    // exactly that packet pending, including every embedded zero.
    std::array<char, 961> data{};
    std::array<char, 960> received{};
    for (std::size_t i = 0; i < data.size(); ++i)
        data[i] = static_cast<char>(i);
    net::Endpoint sender{};
    CHECK(io::sendDatagram(a, destination, data.data(), 960));
    CHECK(io::readable(b, 1200000) == 1);
    for (bool consume : {false, true})
    {
        received.fill(0);
        CHECK(io::readable(b, 0) == 1);
        CHECK(io::receiveDatagram(b, received.data(), 960, consume, sender) == 960);
        CHECK(sender.address == origin.address && sender.port == origin.port);
        CHECK(std::memcmp(received.data(), data.data(), 960) == 0);
    }
    CHECK(io::readable(b, 0) == 0);

    CHECK(io::sendDatagram(a, destination, data.data(), 961));
    CHECK(io::readable(b, 1200000) == 1);
    net::Endpoint untouched{123, 456};
    CHECK(io::receiveDatagram(b, received.data(), 960, true, untouched) < 0);
    CHECK(untouched.address == 123 && untouched.port == 456);
    CHECK(io::readable(b, 0) == 0);
    CHECK(io::sendDatagram(b, origin, data.data(), 0));
    CHECK(io::readable(a, 1200000) == 1);
    CHECK(io::receiveDatagram(a, received.data(), 960, true, sender) == 0);
    CHECK(sender.address == destination.address && sender.port == destination.port);
    CHECK(!io::sendDatagram(net::invalid, destination, data.data(), 1));
    CHECK(!io::sendDatagram(a, destination, nullptr, 1));
    io::release(a);
    io::release(b);
}

static void transfer(net::Socket from, net::Socket to)
{
    constexpr char packet[] = {'D', 'A', 0, 'O', '\n', '\r', 0x1a};
    CHECK(io::sendStream(from, packet, sizeof(packet)));
    char reply[sizeof(packet)]{};
    int offset = 0;
    const int size = static_cast<int>(sizeof(packet));
    while (offset < size)
    {
        CHECK(io::readable(to, 1200000) == 1);
        const int n = io::receiveStream(to, reply + offset, size - offset);
        CHECK(n > 0 && n <= size - offset);
        offset += n;
    }
    CHECK(std::memcmp(packet, reply, sizeof(packet)) == 0);
}

static void tcp()
{
    // Only the test needs a listener. Keep it out of the game provider.
    const auto listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(static_cast<net::Socket>(listener) != net::invalid);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = io::loopback();
    CHECK(!::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)));
    CHECK(!::listen(listener, 1));
    const auto server = static_cast<net::Socket>(listener);
    const auto client = io::connectStream(local(server));
    CHECK(client != net::invalid);
    CHECK(io::readable(server, 1200000) == 1);
    const auto peer = static_cast<net::Socket>(::accept(listener, nullptr, nullptr));
    CHECK(peer != net::invalid);
    io::release(server);
    transfer(client, peer);
    transfer(peer, client);
    io::release(peer);
    char c{};
    CHECK(io::readable(client, 1200000) == 1);
    CHECK(io::receiveStream(client, &c, 1) < 0);
    CHECK(io::receiveStream(net::invalid, &c, 1) < 0);
    CHECK(!io::sendStream(net::invalid, &c, 1));
    io::release(client);
}

int main()
{
    for (int cycle = 0; cycle != 3; ++cycle)
    {
        CHECK(io::start());
        net::Address address = 0;
        CHECK(io::lookup("127.0.0.1", address) && address == io::loopback());
        CHECK(io::numeric("127.0.0.1") == address);
        CHECK(!io::lookup(nullptr, address) && address == io::loopback());
        net::Endpoint parsed{};
        CHECK(net::parseEndpoint("255.255.255.255:1", parsed) && parsed.address == io::broadcast());
        udp();
        tcp();
        io::release(net::invalid);
        io::stop();
    }
    std::puts("TCP and UDP loopback passed, 3 transport lifetimes");
}
