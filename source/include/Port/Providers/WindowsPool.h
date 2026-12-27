#pragma once
#include <cstddef>
#include <windows.h>

namespace dao { namespace port { namespace memory {
// The legacy pool owns the region. The temporary reservation owns just
// the heap lock and must work before the game's allocator has started.
class Reservation
{
    HANDLE heap = nullptr;

  public:
    Reservation() noexcept
    {
        const auto process = ::GetProcessHeap();
        if (process && ::HeapLock(process))
            heap = process;
    }
    Reservation(const Reservation &) = delete;
    Reservation &operator=(const Reservation &) = delete;
    ~Reservation() { unlock(); }
    explicit operator bool() const noexcept { return heap != nullptr; }
    void *reserve(std::size_t bytes) noexcept
    {
        return heap && bytes ? ::HeapAlloc(heap, 0, bytes) : nullptr;
    }
    void unlock() noexcept
    {
        if (heap)
        {
            ::HeapUnlock(heap);
            heap = nullptr;
        }
    }
};
inline void release(void *address) noexcept
{
    if (address)
        ::HeapFree(::GetProcessHeap(), 0, address);
}
inline void debug(const wchar_t *message) noexcept { ::OutputDebugStringW(message); }
}}} // namespace dao::port::memory
