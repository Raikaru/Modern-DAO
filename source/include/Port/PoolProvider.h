#pragma once
#if defined(DAO_POOL_PROVIDER_HEADER)
#include DAO_POOL_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsPool.h"
#else
#include "Port/Providers/StandardPool.h"
#endif
