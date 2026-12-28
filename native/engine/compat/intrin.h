#pragma once
#include <immintrin.h>

// MSVC's compiler barriers constrain reordering without a CPU fence.
#define _ReadBarrier() __atomic_signal_fence(__ATOMIC_ACQUIRE)
#define _WriteBarrier() __atomic_signal_fence(__ATOMIC_RELEASE)
#define _ReadWriteBarrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)
