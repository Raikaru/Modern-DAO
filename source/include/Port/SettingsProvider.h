#pragma once
#include "Port/Settings.h"
#if defined(DAO_SETTINGS_PROVIDER_HEADER)
#include DAO_SETTINGS_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsSettings.h"
#elif defined(__linux__)
#include "Port/Providers/LinuxSettings.h"
#else
#error Define DAO_SETTINGS_PROVIDER_HEADER to provide the profile settings store.
#endif
