#pragma once
#ifdef _WIN32
#include_next <winsock2.h>
#else
#include <windows.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <fcntl.h>
#include <poll.h>
using SOCKET = int;
#define INVALID_SOCKET -1
#define SOCKET_ERROR -1
#define WSAEWOULDBLOCK EWOULDBLOCK
#define WSAEINPROGRESS EINPROGRESS
#define WSAECONNRESET ECONNRESET
#define WSAENOTCONN ENOTCONN
#define WSAECONNREFUSED ECONNREFUSED
#define WSAETIMEDOUT ETIMEDOUT
#define WSAENETUNREACH ENETUNREACH
#define WSAEALREADY EALREADY
#define WSAEISCONN EISCONN
#define WSAEINTR EINTR
#define WSAEMSGSIZE EMSGSIZE
#define WSAEHOSTUNREACH EHOSTUNREACH
#define WSAEADDRINUSE EADDRINUSE
inline int WSAGetLastError()
{
    return errno;
}
inline int closesocket(int fd)
{
    return ::close(fd);
}
inline int ioctlsocket(int fd, unsigned long req, unsigned long *arg)
{
    int value = int(*arg);
    int ret = ::ioctl(fd, req, &value);
    *arg = value;
    return ret;
}
#endif
