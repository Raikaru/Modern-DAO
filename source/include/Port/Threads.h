#pragma once
#if defined(DAO_THREAD_PROVIDER_HEADER)
#include DAO_THREAD_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsThreads.h"
#else
#include "Port/Providers/StandardThreads.h"
#endif
