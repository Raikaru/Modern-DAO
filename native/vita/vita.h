#pragma once
#include <cstdint>

namespace device {
constexpr const char *results = "ux0:data/dao-physics/results.csv";
constexpr const char *marker = "ux0:data/dao-physics/run.txt";
std::uint64_t micros();
void start();
void row(unsigned pass, unsigned index, const char *name, bool ok, std::uint64_t elapsed);
bool publish(const char *temporary);
bool finish(bool pass, bool saved);
#ifdef DAO_VITA_LINK
bool exitPressed();
void listening(const char *address, unsigned port);
void job(const char *name);
void ready(bool pass, bool sent, bool saved);
void stopped(const char *reason);
#endif
} // namespace device
