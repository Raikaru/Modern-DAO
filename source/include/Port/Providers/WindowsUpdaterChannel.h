#pragma once
#include "Port/UpdaterChannel.h"
#include <climits>
#include <windows.h>
#ifndef _WINSOCKAPI_
#include <winsock.h>
#endif

namespace dao { namespace port { namespace updater {
class WindowsChannel final : public Channel
{
    SOCKET control = INVALID_SOCKET;
    SOCKET heartbeat = INVALID_SOCKET;
    bool started = false;

    static void close(SOCKET &socket)
    {
        if (socket != INVALID_SOCKET)
            ::closesocket(socket);
        socket = INVALID_SOCKET;
    }
    static bool configure(SOCKET &socket, unsigned port, bool stream)
    {
        close(socket);
        if (!port || port > 65535)
            return false;
        socket = ::socket(AF_INET, stream ? SOCK_STREAM : SOCK_DGRAM, 0);
        if (socket == INVALID_SOCKET)
            return false;
        sockaddr_in destination{};
        destination.sin_family = AF_INET;
        destination.sin_port = ::htons(static_cast<unsigned short>(port));
        destination.sin_addr.s_addr = ::htonl(stream ? INADDR_LOOPBACK : INADDR_ANY);
        const auto *address = reinterpret_cast<const sockaddr *>(&destination);
        const int result = stream ? ::connect(socket, address, sizeof(destination))
                                  : ::bind(socket, address, sizeof(destination));
        u_long nonblocking = 1;
        if (result == SOCKET_ERROR || ::ioctlsocket(socket, FIONBIO, &nonblocking) == SOCKET_ERROR)
        {
            close(socket);
            return false;
        }
        return true;
    }
    static Read read(SOCKET socket, char *bytes, unsigned capacity, bool stream)
    {
        if (socket == INVALID_SOCKET || !bytes || !capacity || capacity > INT_MAX)
            return {Receive::Failed, 0};
        const int size = static_cast<int>(capacity);
        const int count = stream ? ::recv(socket, bytes, size, 0)
                                 : ::recvfrom(socket, bytes, size, 0, nullptr, nullptr);
        if (count == SOCKET_ERROR)
            return {::WSAGetLastError() == WSAEWOULDBLOCK ? Receive::Pending : Receive::Failed, 0};
        if (count == 0 && stream)
            return {Receive::Closed, 0};
        return {Receive::Data, static_cast<unsigned>(count)};
    }
    WindowsChannel() = default;

  public:
    WindowsChannel(const WindowsChannel &) = delete;
    WindowsChannel &operator=(const WindowsChannel &) = delete;
    ~WindowsChannel() override
    {
        closeControl();
        closeHeartbeat();
        if (started)
            ::WSACleanup();
    }
    static Connection create(unsigned &error)
    {
        std::shared_ptr<WindowsChannel> channel(new WindowsChannel);
        WSADATA data{};
        error = ::WSAStartup(MAKEWORD(2, 2), &data);
        if (error)
            return {};
        channel->started = true;
        return channel;
    }
    bool connectControl(unsigned port) override { return configure(control, port, true); }
    bool openHeartbeat(unsigned port) override { return configure(heartbeat, port, false); }
    void closeControl() override { close(control); }
    void closeHeartbeat() override { close(heartbeat); }
    bool sendCommand(const char *bytes, unsigned count) override
    {
        if (control == INVALID_SOCKET || !bytes || count > INT_MAX)
            return false;
        unsigned sent = 0;
        while (sent < count)
        {
            const int n = ::send(control, bytes + sent, static_cast<int>(count - sent), 0);
            if (n <= 0)
            {
                // A partial command cannot be restarted on the same stream.
                if (sent)
                    closeControl();
                return false;
            }
            sent += n;
        }
        return true;
    }
    Read readControl(char *bytes, unsigned capacity) override { return read(control, bytes, capacity, true); }
    Read readHeartbeat(char *bytes, unsigned capacity) override { return read(heartbeat, bytes, capacity, false); }
};
}}} // namespace dao::port::updater
