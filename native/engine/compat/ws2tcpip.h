#ifdef _WIN32
#include_next <ws2tcpip.h>
#else
#include <winsock2.h>
#endif
