#include "../area/memory.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#ifdef DAO_COUNT_ALLOCATIONS
#include <malloc.h>
#endif

namespace {
using namespace dao::vita;

bool valid(const MemorySample &s)
{
    if (s.heapUsed < -1 || s.heapFree < -1 || s.heapBlocks < -1 || s.largestFree < -1 ||
        s.largestFree > s.heapFree || s.allocations < -1 || s.allocatedBytes < -1) return false;
#ifdef __vita__
    if (s.heapUsed < 0 || s.heapFree < 0 || s.heapBlocks < 0 ||
        s.userFree < 0 || s.cdramFree < 0 || s.phycontFree < 0) return false;
#else
    if (s.userFree != -1 || s.cdramFree != -1 || s.phycontFree != -1) return false;
#endif
    return true;
}
} // namespace

int main()
{
    const auto start = sampleMemory();
    if (!valid(start)) return 1;
#ifdef DAO_COUNT_ALLOCATIONS
    // Indirect calls keep Release optimizers from eliminating the allocations.
    void *(*volatile alloc)(std::size_t) = std::malloc;
    void *(*volatile resize)(void *, std::size_t) = std::realloc;
    void *(*volatile zero)(std::size_t, std::size_t) = std::calloc;
    void *(*volatile aligned)(std::size_t, std::size_t) = ::aligned_alloc;
    void *(*volatile legacy)(std::size_t, std::size_t) = ::memalign;
    void *(*volatile cpp)(std::size_t) = ::operator new;
    void *(*volatile array)(std::size_t) = ::operator new[];
    void *(*volatile overAligned)(std::size_t, std::align_val_t) = ::operator new;

    void *a = alloc(32768);
    if (!a) return 2;
    a = resize(a, 49152);
    void *b = zero(7, 257);
    void *c = aligned(64, 4096);
    void *d = legacy(64, 2048);
    void *e = cpp(12345);
    void *f = array(5432);
    void *g = overAligned(1024, std::align_val_t(64));
    if (!a || !b || !c || !d || !e || !f || !g) return 3;
    const auto peak = sampleMemory();
    const auto calls = peak.allocations - start.allocations;
    const auto bytes = peak.allocatedBytes - start.allocatedBytes;
    std::free(a);
    std::free(b);
    std::free(c);
    std::free(d);
    ::operator delete(e);
    ::operator delete[](f);
    ::operator delete(g, std::align_val_t(64));
    const auto released = sampleMemory();
    std::printf("allocations=%lld bytes=%lld heap=%lld/%lld/%lld largest=%lld\n",
                static_cast<long long>(calls), static_cast<long long>(bytes),
                static_cast<long long>(start.heapUsed), static_cast<long long>(peak.heapUsed),
                static_cast<long long>(released.heapUsed), static_cast<long long>(released.largestFree));
    if (!valid(peak) || !valid(released)) return 4;
    if (calls != 8 || bytes != 32768 + 49152 + 7 * 257 + 4096 + 2048 + 12345 + 5432 + 1024) return 5;
    if (released.allocations != peak.allocations || released.allocatedBytes != peak.allocatedBytes) return 6;
    if (start.heapUsed >= 0 && (peak.heapUsed <= start.heapUsed || peak.heapUsed <= released.heapUsed)) return 7;
#else
    if (start.allocations != -1 || start.allocatedBytes != -1) return 8;
#endif
    return 0;
}
