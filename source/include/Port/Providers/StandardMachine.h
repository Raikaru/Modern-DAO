#pragma once
#include "Port/Machine.h"
#include <thread>

namespace dao { namespace port { namespace machine {
// No Windows installer or update service on this host.
inline std::wstring language() { return {}; }
inline UpdatePorts ports() { return {}; }
inline MachineDetails details() { return {}; }
inline double processBytes() { return 0; }
inline unsigned processorInfo() { return std::thread::hardware_concurrency(); }
}}} // namespace dao::port::machine
