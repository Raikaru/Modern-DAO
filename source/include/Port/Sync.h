#pragma once
#if defined(DAO_SYNC_PROVIDER_HEADER)
#include DAO_SYNC_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsSync.h"
#else
#include "Port/Providers/StandardSync.h"
#endif
