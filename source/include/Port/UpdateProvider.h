#pragma once
#include "Port/UpdateService.h"
#if defined(DAO_UPDATE_PROVIDER_HEADER)
#include DAO_UPDATE_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsUpdater.h"
#else
#error Define DAO_UPDATE_PROVIDER_HEADER to select the optional updater service.
#endif
