#pragma once
#include "Port/UpdateService.h"
#if defined(DAO_UPDATE_PROVIDER_HEADER)
#include DAO_UPDATE_PROVIDER_HEADER
#elif defined(_WIN32) && !defined(DAO_DISABLE_UPDATER)
#include "Port/Providers/WindowsUpdater.h"
#else
#include "Port/Providers/OfflineUpdater.h"
#endif
