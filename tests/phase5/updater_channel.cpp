#include "Port/UpdateProvider.h"
#include "Port/UpdaterChannel.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <thread>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (false)

namespace updater = dao::port::updater;

// An absent service must not initialize networking or contact the configured
// port, even when another application happens to own it.
struct Host
{
    unsigned connections = 0;
    bool present = false;
    bool installed() const { return present; }
    unsigned error() const { return 1060; }
    updater::Connection createChannel(unsigned &error)
    {
        ++connections;
        error = 77;
        return {};
    }
};

#if defined(_WIN32) && !defined(DAO_DISABLE_UPDATER) && !defined(DAO_UPDATE_PROVIDER_HEADER)
struct Peer
{
    SOCKET socket = INVALID_SOCKET;
    sockaddr_in address{};
    Peer() = default;
    Peer(const Peer &) = delete;
    Peer &operator=(const Peer &) = delete;
    ~Peer() { close(); }
    void close()
    {
        if (socket != INVALID_SOCKET)
            ::closesocket(socket);
        socket = INVALID_SOCKET;
    }
    unsigned bindLocal(int protocol)
    {
        socket = ::socket(AF_INET, protocol, 0);
        CHECK(socket != INVALID_SOCKET);
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
        auto *location = reinterpret_cast<sockaddr *>(&address);
        int size = sizeof(address);
        CHECK(::bind(socket, location, size) == 0);
        CHECK(::getsockname(socket, location, &size) == 0);
        return ::ntohs(address.sin_port);
    }
};

template<class Read> static updater::Read next(Read read)
{
    for (int i = 0; i < 200; ++i)
    {
        auto value = read();
        if (value.result != updater::Receive::Pending)
            return value;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return {updater::Receive::Failed, 0};
}

static void transport()
{
    // The endpoints belong to this test. Do not use the game's ports,
    // issue service commands or contact an external host.
    unsigned error = 0;
    auto channel = updater::WindowsChannel::create(error);
    CHECK(channel && !error);
    CHECK(!channel->connectControl(0) && !channel->openHeartbeat(65536));
    Peer listener, server, temporary, sender;
    const auto port = listener.bindLocal(SOCK_STREAM);
    CHECK(::listen(listener.socket, 1) == 0);
    CHECK(channel->connectControl(port));
    server.socket = ::accept(listener.socket, nullptr, nullptr);
    CHECK(server.socket != INVALID_SOCKET);
    char bytes[16]{};
    auto control = [&] { return channel->readControl(bytes, sizeof(bytes)); };
    CHECK(control().result == updater::Receive::Pending);
    const char request[] = "sample";
    CHECK(channel->sendCommand(request, sizeof(request)));
    unsigned received = 0;
    while (received < sizeof(request))
    {
        const int count = ::recv(server.socket, bytes + received, static_cast<int>(sizeof(bytes) - received), 0);
        CHECK(count > 0);
        received += count;
    }
    CHECK(!std::memcmp(bytes, request, sizeof(request)));
    CHECK(::send(server.socket, "A", 1, 0) == 1);
    CHECK(next(control).count == 1 && bytes[0] == 'A');
    server.close();
    CHECK(next(control).result == updater::Receive::Closed);
    channel->closeControl();
    channel->closeControl();
    CHECK(!channel->sendCommand(request, sizeof(request)));
    CHECK(control().result == updater::Receive::Failed);

    const auto udp = temporary.bindLocal(SOCK_DGRAM);
    temporary.close();
    sender.bindLocal(SOCK_DGRAM);
    CHECK(channel->openHeartbeat(udp));
    auto heartbeat = [&] { return channel->readHeartbeat(bytes, sizeof(bytes)); };
    CHECK(heartbeat().result == updater::Receive::Pending);
    CHECK(::sendto(sender.socket, request, sizeof(request), 0,
                   reinterpret_cast<const sockaddr *>(&temporary.address), sizeof(temporary.address)) == sizeof(request));
    const auto message = next(heartbeat);
    CHECK(message.result == updater::Receive::Data && message.count == sizeof(request));
    CHECK(!std::memcmp(bytes, request, sizeof(request)));
    channel->closeHeartbeat();
    CHECK(heartbeat().result == updater::Receive::Failed);
}
#endif

int main()
{
    Host host;
    unsigned error = 0;
    CHECK(!updater::openChannel(host, error) && error == 1060 && !host.connections);
    host.present = true;
    CHECK(!updater::openChannel(host, error) && error == 77 && host.connections == 1);
#if defined(_WIN32) && !defined(DAO_DISABLE_UPDATER) && !defined(DAO_UPDATE_PROVIDER_HEADER)
    transport();
    std::puts("Updater missing-service policy and isolated loopback transport passed.");
#elif !defined(DAO_UPDATE_PROVIDER_HEADER)
    updater::Backend offline;
    CHECK(!updater::openChannel(offline, error) && !error);
    CHECK(!offline.start());
    std::puts("Updater missing-service policy and offline provider passed.");
#endif
}
