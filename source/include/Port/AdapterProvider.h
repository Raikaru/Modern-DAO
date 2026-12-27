#pragma once
#include "Port/Adapter.h"
#if defined(DAO_ADAPTER_PROVIDER_HEADER)
#include DAO_ADAPTER_PROVIDER_HEADER
#elif defined(_WIN32)
#include "Port/Providers/WindowsAdapter.h"
#else
namespace dao { namespace port { namespace adapter {
// The estimate is optional. An unrecognized host uses the engine fallback.
inline std::uint64_t videoMemoryBytes() { return 0; }
}}}
#endif
