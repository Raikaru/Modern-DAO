#pragma once
#include "Port/Input.h"
#include "Port/Window.h"
#if defined(DAO_INPUT_PROVIDER_HEADER)
#include DAO_INPUT_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsInput.h"
#else
#error Define DAO_INPUT_PROVIDER_HEADER to select a keyboard and mouse backend.
#endif
