#pragma once
#if defined(DAO_TEXT_PROVIDER_HEADER)
#include DAO_TEXT_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsText.h"
#else
#include "Port/Providers/StandardText.h"
#endif
