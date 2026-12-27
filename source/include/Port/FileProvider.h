#pragma once
#include "Port/Files.h"
#if defined(DAO_FILE_PROVIDER_HEADER)
#include DAO_FILE_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsFiles.h"
#elif defined(__linux__)
#include "Port/Providers/LinuxFiles.h"
#else
#error Define DAO_FILE_PROVIDER_HEADER for file handles, directory enumeration and change notification.
#endif
