#pragma once
#include <cstdint>

namespace device {
constexpr const char *results = "ux0:data/dao-physics/results.csv";
constexpr const char *marker = "ux0:data/dao-physics/run.txt";
std::uint64_t micros();
void start();
void row(unsigned pass, unsigned index, const char *name, bool ok, std::uint64_t elapsed);
bool publish(const char *temporary);
void finish(bool pass, bool saved);
} // namespace device
