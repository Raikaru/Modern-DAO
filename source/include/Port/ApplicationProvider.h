#pragma once
#include "Port/Application.h"

#if defined(DAO_APPLICATION_PROVIDER_HEADER)
#include DAO_APPLICATION_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsApplication.h"
#else
#error Define DAO_APPLICATION_PROVIDER_HEADER to provide dao::port::application() for this host.
#endif
