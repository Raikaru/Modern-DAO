#include "memory.h"

#include <atomic>
#include <cstddef>
#include <limits>
#include <new>

#if defined(__vita__)
#include <malloc.h>
#include <psp2/kernel/sysmem.h>
// VitaSDK newlib reserves one contiguous memblock at startup. This accessor
// is in the SDK's sbrk object, but older SDKs may lack it.
extern "C" std::size_t _get_vita_heap_size() __attribute__((weak));
#elif defined(__GLIBC__)
#include <malloc.h>
#if __GLIBC_PREREQ(2, 33)
#define DAO_HAS_MALLINFO2
#endif
#endif

namespace {
// The allocator reports the top chunk separately. Its size is conclusive
// if it dominates all other free chunks combined. With only one other
// chunk the split is also exact. Never probe by making large allocations.
constexpr std::int64_t largestSpan(std::int64_t total, std::int64_t tail, std::int64_t others)
{
    if (total < 0 || tail < 0 || tail > total || others < 0) return -1;
    const auto rest = total - tail;
    if (tail >= rest) return tail;
    return others == 1 ? rest : -1;
}

static_assert(largestSpan(100, 70, 2) == 70);
static_assert(largestSpan(100, 20, 1) == 80);
static_assert(largestSpan(100, 20, 2) == -1);

#ifdef DAO_COUNT_ALLOCATIONS
std::atomic<std::uint64_t> requests{0}, requestedBytes{0};
#ifdef DAO_HOST_SIZE_ARG
thread_local unsigned newDepth;
#endif

void *record(void *result, std::size_t size)
{
#ifdef DAO_HOST_SIZE_ARG
    if (newDepth) return result;
#endif
    if (result) {
        requests.fetch_add(1, std::memory_order_relaxed);
        requestedBytes.fetch_add(size, std::memory_order_relaxed);
    }
    return result;
}
#endif
} // namespace

#ifdef DAO_COUNT_ALLOCATIONS
// Linker hooks leave allocation, failure handling, alignment and deallocation
// to the actual runtime. On Vita the SDK's static operator new calls malloc,
// and Box3D uses aligned_alloc. Wrapping private newlib _r functions as well
// would count those requests a second time.
extern "C" {
void *__real_malloc(std::size_t);
void *__real_calloc(std::size_t, std::size_t);
void *__real_realloc(void *, std::size_t);
void *__real_aligned_alloc(std::size_t, std::size_t);
void *__real_memalign(std::size_t, std::size_t);

void *__wrap_malloc(std::size_t bytes) { return record(__real_malloc(bytes), bytes); }

void *__wrap_calloc(std::size_t count, std::size_t bytes)
{
    return record(__real_calloc(count, bytes), count * bytes);
}

void *__wrap_realloc(void *ptr, std::size_t bytes)
{
    return record(__real_realloc(ptr, bytes), bytes);
}

void *__wrap_aligned_alloc(std::size_t alignment, std::size_t bytes)
{
    return record(__real_aligned_alloc(alignment, bytes), bytes);
}

void *__wrap_memalign(std::size_t alignment, std::size_t bytes)
{
    return record(__real_memalign(alignment, bytes), bytes);
}
}

#ifdef DAO_HOST_SIZE_ARG
// On Linux the executable usually links shared libstdc++. Count the outer
// new expression even if a static runtime delegates to another wrapped call.
template<class Function, class... Args>
static void *cppRequest(Function allocate, std::size_t bytes, Args... args)
{
    struct Scope {
        Scope() { ++newDepth; }
        ~Scope() { --newDepth; }
    };
    void *result;
    {
        Scope guard;
        result = allocate(bytes, args...);
    }
    return record(result, bytes);
}

extern "C" {
void *realNew(std::size_t) __asm__("__real__Znw" DAO_HOST_SIZE_ARG);
void *realArray(std::size_t) __asm__("__real__Zna" DAO_HOST_SIZE_ARG);
void *realAligned(std::size_t, std::align_val_t) __asm__("__real__Znw" DAO_HOST_SIZE_ARG "St11align_val_t");
void *realAlignedArray(std::size_t, std::align_val_t) __asm__("__real__Zna" DAO_HOST_SIZE_ARG "St11align_val_t");
void *wrapNew(std::size_t) __asm__("__wrap__Znw" DAO_HOST_SIZE_ARG);
void *wrapArray(std::size_t) __asm__("__wrap__Zna" DAO_HOST_SIZE_ARG);
void *wrapAligned(std::size_t, std::align_val_t) __asm__("__wrap__Znw" DAO_HOST_SIZE_ARG "St11align_val_t");
void *wrapAlignedArray(std::size_t, std::align_val_t) __asm__("__wrap__Zna" DAO_HOST_SIZE_ARG "St11align_val_t");

void *wrapNew(std::size_t bytes) { return cppRequest(realNew, bytes); }
void *wrapArray(std::size_t bytes) { return cppRequest(realArray, bytes); }
void *wrapAligned(std::size_t bytes, std::align_val_t a) { return cppRequest(realAligned, bytes, a); }
void *wrapAlignedArray(std::size_t bytes, std::align_val_t a) { return cppRequest(realAlignedArray, bytes, a); }
}
#endif
#endif

namespace dao::vita {
MemorySample sampleMemory()
{
    MemorySample result;
#if defined(__vita__)
    const auto heap = mallinfo();
    result.heapUsed = heap.uordblks;
    result.heapBlocks = heap.ordblks;
    if (_get_vita_heap_size) {
        const std::int64_t unused = std::int64_t(_get_vita_heap_size()) - heap.arena;
        if (unused >= 0) {
            result.heapFree = unused + heap.fordblks;
            // Newlib's free count includes its top chunk when present.
            result.largestFree = largestSpan(result.heapFree, unused + heap.keepcost,
                                              result.heapBlocks - (heap.keepcost > 0));
        }
    }
    SceKernelFreeMemorySizeInfo info{};
    info.size = sizeof(info);
    if (sceKernelGetFreeMemorySize(&info) >= 0) {
        if (info.size_user >= 0) result.userFree = info.size_user;
        if (info.size_cdram >= 0) result.cdramFree = info.size_cdram;
        if (info.size_phycont >= 0) result.phycontFree = info.size_phycont;
    }
#elif defined(DAO_HAS_MALLINFO2)
    // glibc has no fixed process heap reservation. Count mmap allocations
    // as used, and count both ordinary and fast-bin chunks as free.
    const auto heap = mallinfo2();
    result.heapUsed = heap.uordblks + heap.hblkhd;
    result.heapFree = heap.fordblks;
    result.heapBlocks = heap.ordblks + heap.smblks;
    result.largestFree = largestSpan(result.heapFree, heap.keepcost, result.heapBlocks - (heap.keepcost > 0));
#endif
#ifdef DAO_COUNT_ALLOCATIONS
    result.allocations = requests.load(std::memory_order_relaxed);
    result.allocatedBytes = requestedBytes.load(std::memory_order_relaxed);
#endif
    return result;
}
} // namespace dao::vita
