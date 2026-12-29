// The Box3D solver's internal ABI is C. Compile this file for the scalar
// baseline so it is safe even on a Linux CPU that lacks NEON.
#include "contact_solver.h"
#include "manifold.h"
#include <stdatomic.h>
#include <stdint.h>

static bool enabled;
static _Atomic uint64_t calls;

void daoSelectWideNeon(bool value)
{
    enabled = value;
    atomic_store_explicit(&calls, 0, memory_order_relaxed);
}

bool daoUsingWideNeon(void) { return enabled; }
uint64_t daoWideNeonCalls(void) { return atomic_load_explicit(&calls, memory_order_relaxed); }

static inline bool useNeon(void)
{
    if (!enabled) return false;
    atomic_fetch_add_explicit(&calls, 1, memory_order_relaxed);
    return true;
}

// Match every declaration against the upstream prototype, including the
// by-value block and transform arguments. GNU ld and LLD resolve __real_
// to the original implementation when --wrap is enabled for an entry.
#define DAO_DECLARE(name)                  \
    extern __typeof__(name) __real_##name; \
    extern __typeof__(name) __wrap_##name; \
    extern __typeof__(name) daoNeon_##name

#define DAO_SIZE(name)                                      \
    DAO_DECLARE(name);                                      \
    int __wrap_##name(void)                                 \
    {                                                       \
        return enabled ? daoNeon_##name() : __real_##name(); \
    }

#define DAO_CONTACT(name)                                                 \
    DAO_DECLARE(name);                                                    \
    void __wrap_##name(b3SolverBlock block, b3StepContext *context)       \
    {                                                                     \
        if (useNeon()) daoNeon_##name(block, context);                    \
        else __real_##name(block, context);                               \
    }

#define DAO_STORE(name)                                                              \
    DAO_DECLARE(name);                                                               \
    void __wrap_##name(b3SolverBlock block, b3StepContext *context, int workerIndex) \
    {                                                                                \
        if (useNeon()) daoNeon_##name(block, context, workerIndex);                   \
        else __real_##name(block, context, workerIndex);                              \
    }

#define DAO_AXIS(name)                                                                             \
    DAO_DECLARE(name);                                                                             \
    b3AxisQuery __wrap_##name(const b3HullData *a, const b3HullData *b, b3Transform xf, bool early) \
    {                                                                                              \
        if (useNeon()) return daoNeon_##name(a, b, xf, early);                                      \
        return __real_##name(a, b, xf, early);                                                     \
    }

#include "kernels.def"
