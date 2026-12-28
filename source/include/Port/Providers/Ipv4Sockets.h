#pragma once
#include "Port/Network.h"
#include <climits>
#include <cstddef>
#include <memory>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace dao { namespace port { namespace network { namespace transport {
namespace detail {
#ifdef _WIN32
using Native = SOCKET;
using Length = int;
constexpr int sendFlags = 0;
static_assert(sizeof(Native) == sizeof(Socket), "A socket must fit the receive task");
#else
using Native = int;
using Length = socklen_t;
constexpr int sendFlags = MSG_NOSIGNAL;
#endif

inline Native handle(Socket value)
{
#ifdef _WIN32
    return value;
#else
    return value > INT_MAX ? -1 : static_cast<int>(value);
#endif
}

inline sockaddr_in native(Endpoint endpoint)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = endpoint.address;
    address.sin_port = htons(endpoint.port);
    return address;
}

inline Endpoint endpoint(const sockaddr_in &address)
{
    return {address.sin_addr.s_addr, ntohs(address.sin_port)};
}

inline bool hostname(char (&name)[256])
{
    name[255] = '\0';
    return ::gethostname(name, 255) == 0;
}
} // namespace detail

inline bool start()
{
#ifdef _WIN32
    WSADATA data{};
    if (::WSAStartup(MAKEWORD(2, 0), &data))
        return false;
    if (data.wVersion != MAKEWORD(2, 0))
    {
        ::WSACleanup();
        return false;
    }
#endif
    return true;
}

inline void stop()
{
#ifdef _WIN32
    ::WSACleanup();
#endif
}

inline void release(Socket value)
{
    const auto fd = detail::handle(value);
#ifdef _WIN32
    if (fd != INVALID_SOCKET)
        ::closesocket(fd);
#else
    if (fd >= 0)
        ::close(fd);
#endif
}

inline Address loopback() { return htonl(INADDR_LOOPBACK); }
inline Address broadcast() { return htonl(INADDR_BROADCAST); }

// Only the first address is needed by a lookup. Local interface discovery
// may request more. No pointer returned by the OS escapes this function.
template<class Visitor>
inline void addresses(const char *name, Visitor visit, int flags = 0)
{
    if (!name || !*name)
        return;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = flags;
    addrinfo *result = nullptr;
    if (::getaddrinfo(name, nullptr, &hints, &result))
        return;
    std::unique_ptr<addrinfo, decltype(&::freeaddrinfo)> guard(result, &::freeaddrinfo);
    for (const auto *p = result; p; p = p->ai_next)
    {
        if (!p->ai_addr || p->ai_family != AF_INET || p->ai_addrlen < sizeof(sockaddr_in))
            continue;
        sockaddr_in address{};
        std::memcpy(&address, p->ai_addr, sizeof(address));
        if (!visit(address.sin_addr.s_addr))
            break;
    }
}

inline Address numeric(const char *name)
{
    // Numeric input must never trigger a DNS lookup. Preserve the legacy
    // all-ones value when no IPv4 address could be parsed.
    Address result = broadcast();
    addresses(name, [&](Address address) {
        result = address;
        return false;
    }, AI_NUMERICHOST);
    return result;
}

inline bool lookup(const char *name, Address &out)
{
    bool found = false;
    addresses(name, [&](Address address) {
        out = address;
        found = true;
        return false;
    });
    return found;
}

inline bool localAddress(Address &out)
{
    char name[256]{};
    if (detail::hostname(name))
        return lookup(name, out);
    if (!start())
        return false;
    const bool ok = detail::hostname(name) && lookup(name, out);
    stop();
    return ok;
}

template<class Visitor>
inline void localAddresses(Visitor visit)
{
    char name[256]{};
    if (detail::hostname(name))
        addresses(name, visit);
}

// A positive value means readable. Preserve the engine's microsecond
// polling budget and use a blocking wait only for its synchronous TCP read.
inline int readable(Socket socket, int microseconds, bool blocking = false)
{
    if (socket == invalid || microseconds < 0)
        return -1;
    const auto fd = detail::handle(socket);
#ifdef _WIN32
    timeval timeout{microseconds / 1000000, microseconds % 1000000};
    fd_set ready;
    FD_ZERO(&ready);
    FD_SET(fd, &ready);
    return ::select(0, &ready, nullptr, nullptr, blocking ? nullptr : &timeout);
#else
    if (fd < 0)
        return -1;
    timespec timeout{microseconds / 1000000, (microseconds % 1000000) * 1000L};
    pollfd ready{fd, POLLIN, 0};
    const int result = ::ppoll(&ready, 1, blocking ? nullptr : &timeout, nullptr);
    if (result < 0 && errno == EINTR && !blocking)
        return 0;
    return result > 0 && !(ready.revents & (POLLIN | POLLHUP)) ? -1 : result;
#endif
}

inline bool boundEndpoint(Socket socket, Endpoint &out)
{
    sockaddr_in bound{};
    detail::Length length = sizeof(bound);
    if (::getsockname(detail::handle(socket), reinterpret_cast<sockaddr *>(&bound), &length) ||
        bound.sin_family != AF_INET || length < sizeof(bound))
        return false;
    out = detail::endpoint(bound);
    return true;
}

inline Socket bindDatagram(Endpoint local, bool allowBroadcast)
{
    const auto fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    const auto socket = static_cast<Socket>(fd);
    if (socket == invalid)
        return invalid;
    const auto address = detail::native(local);
    const int on = 1;
    if (::bind(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) ||
        (allowBroadcast && ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST,
                                         reinterpret_cast<const char *>(&on), sizeof(on))))
    {
        release(socket);
        return invalid;
    }
    return socket;
}

inline bool sendDatagram(Socket socket, Endpoint target, const void *data, unsigned size)
{
    if (socket == invalid || size > INT_MAX || (!data && size))
        return false;
    const auto address = detail::native(target);
    return ::sendto(detail::handle(socket), static_cast<const char *>(data), static_cast<int>(size),
                    detail::sendFlags, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) ==
           static_cast<int>(size);
}

inline int receiveDatagram(Socket socket, char *data, unsigned capacity, bool consume, Endpoint &from)
{
    if (socket == invalid || !data || !capacity || capacity > INT_MAX)
        return -1;
    sockaddr_in sender{};
    detail::Length length = sizeof(sender);
    int flags = consume ? 0 : MSG_PEEK;
#ifndef _WIN32
    // Winsock reports WSAEMSGSIZE for oversized datagrams. Linux needs
    // MSG_TRUNC to tell a full packet from a truncated one.
    flags |= MSG_TRUNC;
#endif
    const auto bytes = ::recvfrom(detail::handle(socket), data, static_cast<int>(capacity), flags,
                                  reinterpret_cast<sockaddr *>(&sender), &length);
    if (bytes < 0 || bytes > static_cast<int>(capacity) || sender.sin_family != AF_INET ||
        length < sizeof(sender))
        return -1;
    from = detail::endpoint(sender);
    return static_cast<int>(bytes);
}

inline Socket connectStream(Endpoint remote)
{
    const auto fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const auto socket = static_cast<Socket>(fd);
    if (socket == invalid)
        return invalid;
    const auto address = detail::native(remote);
    if (::connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)))
    {
        release(socket);
        return invalid;
    }
    return socket;
}

inline bool sendStream(Socket socket, const char *data, int size)
{
    return socket != invalid && size >= 0 && (data || !size) &&
           ::send(detail::handle(socket), data, size, detail::sendFlags) == size;
}

inline int receiveStream(Socket socket, char *data, int capacity)
{
    if (!data || capacity <= 0 || readable(socket, 0, true) <= 0)
        return -1;
    const auto count = ::recv(detail::handle(socket), data, capacity, 0);
    return count > 0 ? static_cast<int>(count) : -1;
}
}}}} // namespace dao::port::network::transport
