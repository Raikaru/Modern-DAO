#pragma once
#include "Port/Network.h"
#if defined(DAO_NETWORK_PROVIDER_HEADER)
#include DAO_NETWORK_PROVIDER_HEADER
#elif defined(_WIN32) || defined(__linux__)
#include "Port/Providers/Ipv4Sockets.h"
#else
#error Define DAO_NETWORK_PROVIDER_HEADER for game TCP and UDP transport.
#endif
