#pragma once
#include <atomic>
#include <cstdint>

namespace Multithreading
{
// TaskGroup publishes the queue length before workers claim indices.
// PostDecrement must return the index that belonged to the caller.
class AtomicInt
{
  public:
    AtomicInt() : value(0)
    {
    }
    int PostDecrement(); // 0x004EBB50
    void Exchange(long v);
    long Get() const; // 0x004621C0

  private:
    std::atomic<std::int32_t> value;
};
static_assert(sizeof(AtomicInt) == 4, "Task counters must stay 32-bit");
} // namespace Multithreading
