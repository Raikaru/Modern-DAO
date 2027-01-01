// Exercise the Linux game's actual arena and lock code without a game install.
#include "ECPrivate/MemoryManager.h"
#include "ECPrivate/Overflow.h"
#include "ECMemory/PoolScope.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

using ECPrivate::Block;
using ECPrivate::Pool;

namespace {
Pool *current;

void check(bool ok, const char *message)
{
    if (!ok) {
        std::fprintf(stderr, "Pool test failed at %s\n", message);
        std::exit(1);
    }
}

// Walk the boundary tags independently of the size lists.
void validate(Pool &pool)
{
    unsigned bytes = 0, freeBytes = 0, largest = 0;
    unsigned count = 0;
    for (Block *p = pool.firstBlock; p; p = pool.GetNextBlock(p)) {
        check(p->size >= sizeof(Block) + sizeof(Block::Footer) && p->size <= pool.usableSize - bytes, "block bounds");
        bytes += p->size;
        check(p->EndFooter()->size == p->size, "footer");
        if (p->flags) continue;
        freeBytes += p->size;
        largest = std::max(largest, p->size);
        ++count;
    }
    check(bytes == pool.usableSize && freeBytes == pool.GetFreeBytes(), "free byte count");
    check(largest == pool.GetLargestFreeBlock(), "largest block");
    for (int i = 0; i < Pool::kFreeListCount; ++i) {
        Block *previous = nullptr;
        for (Block *p = pool.freeLists[i]; p; p = p->next) {
            check(count && p->prev == previous && !p->flags, "free links");
            check(Pool::FreeListIndex(p->size) == i, "wrong size class");
            previous = p;
            --count;
        }
    }
    check(!count, "lost free blocks");
}

struct Slot {
    unsigned char *ptr = nullptr;
    unsigned size = 0, alignment = 0;
    unsigned char fill = 0;
    void verify() const {
        check(ptr && !(reinterpret_cast<uintptr_t>(ptr) & (alignment - 1)), "alignment");
        check(current->GetRequestedSize(ptr) == size, "requested size");
        check(std::all_of(ptr, ptr + size, [this](unsigned char x) { return x == fill; }), "payload");
    }
};
} // namespace

// Pool::Reallocate can fall back to a fresh block in the current pool.
extern "C" void PoolIdPush(unsigned id) { check(id == 0, "push pool"); }
extern "C" void PoolIdPop(unsigned id) { check(id == 0, "pop pool"); }
void ECPrivate::LogPrintf(const wchar_t *, ...) {}
void *ECMemory::Allocate(unsigned size, int shift) { return current->Allocate(size, 0, 0, shift); }

int main()
{
    std::vector<unsigned char> arena(2u << 20);
    Pool pool;
    current = &pool;
    check(pool.Initialize(0, L"fixture", arena.data(), arena.size(), 4, 0), "initialize");
    validate(pool);
    check(!pool.Allocate(pool.usableSize, 0, 0, 4), "header cannot fit");
    for (unsigned n = 1; n < (1u << 20); ++n) {
        int index = Pool::FreeListIndex(n);
        check(index >= 0 && index < Pool::kFreeListCount && (!index || Pool::FreeListLimit(index - 1) <= int(n))
              && (index == Pool::kFreeListCount - 1 || int(n) < Pool::FreeListLimit(index)), "size class bounds");
    }

    constexpr unsigned requests[]{1, 8, 16, 24, 40, 44, 48, 56, 72, 88, 144, 224, 476, 479, 480, 481, 511,
                                  512, 513, 992, 1024, 1025, 4096};
    std::array<Slot, 512> slots{};
    std::mt19937 random(5829);
    for (int iteration = 0; iteration < 50000; ++iteration) {
        auto &s = slots[random() % slots.size()];
        unsigned size = requests[random() % std::size(requests)];
        if (s.ptr) {
            s.verify();
            if (random() % 2) {
                pool.Free(s.ptr);
                s = {};
                continue;
            }
            auto p = static_cast<unsigned char *>(pool.Reallocate(s.ptr, size));
            check(p && std::all_of(p, p + std::min(size, s.size), [&](unsigned char v) { return v == s.fill; }),
                  "reallocation prefix");
            s.ptr = p;
        } else {
            unsigned shift = 4 + random() % 4;
            s.ptr = static_cast<unsigned char *>(pool.Allocate(size, 0, 0, shift));
            check(s.ptr, "allocation");
            s.alignment = 1u << shift;
        }
        s.fill = static_cast<unsigned char>(random());
        s.size = size;
        std::memset(s.ptr, s.fill, size);
        s.verify();
        if (iteration % 151 == 0) validate(pool);
    }
    for (const auto &s : slots) if (s.ptr) {
        s.verify();
        pool.Free(s.ptr);
    }
    validate(pool);
    check(pool.GetLargestFreeBlock() == pool.usableSize, "arena coalescing");
    check(pool.TakeFreeBlock(1) == pool.firstBlock && !pool.TakeFreeBlock(1), "empty list lookup");

    // Extra arenas appear as they fill, and also for a request above one step.
    static ECPrivate::Overflow more(1u << 20);
    std::vector<unsigned char *> held;
    for (int i = 0; i < 12; ++i) {
        auto *p = static_cast<unsigned char *>(more.Allocate(300000, 4));
        check(p && more.FindContaining(p) && more.FindContaining(p)->GetRequestedSize(p) == 300000, "overflow block");
        std::memset(p, i, 300000);
        held.push_back(p);
    }
    check(more.Count() == 4, "three blocks fit each arena");
    void *big = more.Allocate(3u << 20, 4);
    check(big && more.Count() == 5, "oversized request");
    check(!more.Allocate(0x7fffffffu, 4) && more.Count() == 5, "impossible request");
    check(!more.FindContaining(arena.data()), "foreign address");
    for (int i = 0; i < 12; ++i) {
        check(held[i][0] == i && held[i][299999] == i, "overflow payload");
        more.FindContaining(held[i])->Free(held[i]);
    }
    check(more.Allocate(900000, 4) && more.Count() == 5, "freed space is reused");
    std::puts("Pool classes, alignment, growth, payloads and coalescing passed");
}
