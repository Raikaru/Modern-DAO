#pragma once
#include "ECPrivate/MemoryManager.h"
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <new>

namespace ECPrivate
{
// Extra arenas for the port's main pool. They are added when the game's own
// arena fills, carry the main pool's id and are never returned. Nothing here
// may use operator new, which the game routes back into these pools.
class Overflow
{
  public:
    explicit Overflow(unsigned int step) : step(step) {}

    // Moving a block holds its own arena's lock while allocating in another,
    // so callers serialise Reallocate on the main pool with this.
    std::mutex moving;

    unsigned int Count() const { return count.load(std::memory_order_acquire); }
    Pool &At(unsigned int index) { return *pools[index]; }

    Pool *FindContaining(void *ptr)
    {
        for (unsigned int i = 0, n = Count(); i < n; ++i)
            if (pools[i]->ContainsAddress(ptr))
                return pools[i];
        return nullptr;
    }

    void *Allocate(unsigned int size, int alignShift)
    {
        unsigned int tried = Count();
        for (unsigned int i = 0; i < tried; ++i)
            if (void *result = pools[i]->Allocate(size, 0x7fffffff, 0x7fffffff, alignShift))
                return result;

        std::lock_guard<std::mutex> lock(growth);
        // Another thread may have added an arena while this one waited.
        for (unsigned int i = tried; i < Count(); ++i)
            if (void *result = pools[i]->Allocate(size, 0x7fffffff, 0x7fffffff, alignShift))
                return result;

        // The pools count in 32 bits, which bounds a single arena.
        const unsigned int slack = 1u << 16, largest = 0x70000000u; // slack covers block headers
        const unsigned int index = Count();
        if (index == kMax || size > largest - slack)
            return nullptr;
        const unsigned int bytes = size + slack > step ? size + slack : step;
        void *memory = std::malloc(bytes);
        void *object = std::malloc(sizeof(Pool));
        if (memory == nullptr || object == nullptr)
        {
            std::free(memory);
            std::free(object);
            return nullptr;
        }
        Pool *pool = ::new (object) Pool();
        void *result = nullptr;
        if (pool->Initialize(0, L"Main Pool", memory, bytes, 4, 0))
            result = pool->Allocate(size, 0x7fffffff, 0x7fffffff, alignShift);
        if (result == nullptr)
        {
            pool->~Pool();
            std::free(object);
            std::free(memory);
            return nullptr;
        }
        pools[index] = pool;
        count.store(index + 1, std::memory_order_release);
        return result;
    }

  private:
    static constexpr unsigned int kMax = 64;
    Pool *pools[kMax]{};
    std::atomic<unsigned int> count{0};
    std::mutex growth;
    const unsigned int step;
};
} // namespace ECPrivate
