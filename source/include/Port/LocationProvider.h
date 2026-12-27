#pragma once
#include "Port/Locations.h"
#if defined(DAO_LOCATION_PROVIDER_HEADER)
#include DAO_LOCATION_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsLocations.h"
#elif defined(__linux__)
#include "Port/Providers/LinuxLocations.h"
#else
#error Define DAO_LOCATION_PROVIDER_HEADER to resolve the executable, absolute paths and documents.
#endif
