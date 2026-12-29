#include "simd.h"

#ifdef DAO_AREA_ARM_NEON
#if defined(__linux__)
#include <asm/hwcap.h>
#include <sys/auxv.h>
#endif

extern "C" {
void daoSelectWideNeon(bool);
bool daoUsingWideNeon();
std::uint64_t daoWideNeonCalls();
}
#endif

namespace dao::vita {
#ifdef DAO_AREA_ARM_NEON
bool neonAvailable()
{
#ifdef __vita__
    return true;
#elif defined(__linux__)
    return (getauxval(AT_HWCAP) & HWCAP_NEON) != 0;
#else
    return false;
#endif
}

void selectNeon(bool enabled) { daoSelectWideNeon(enabled && neonAvailable()); }
bool usingNeon() { return daoUsingWideNeon(); }
std::uint64_t neonCalls() { return daoWideNeonCalls(); }
#else
bool neonAvailable() { return false; }
void selectNeon(bool) {}
bool usingNeon() { return false; }
std::uint64_t neonCalls() { return 0; }
#endif
} // namespace dao::vita
