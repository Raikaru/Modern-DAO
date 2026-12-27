#pragma once
#include "Port/Machine.h"
#if defined(DAO_MACHINE_PROVIDER_HEADER)
#include DAO_MACHINE_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsMachine.h"
#else
#include "Port/Providers/StandardMachine.h"
#endif
