#pragma once
#include "Port/Window.h"
#if defined(DAO_WINDOW_PROVIDER_HEADER)
#include DAO_WINDOW_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsDisplay.h"
#else
#error Define DAO_WINDOW_PROVIDER_HEADER to select a window backend.
#endif
