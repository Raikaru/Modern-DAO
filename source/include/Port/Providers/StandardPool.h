#pragma once
#include <cstddef>
#include <cstdlib>
#include <cstdio>
#include <cwchar>

namespace dao { namespace port { namespace memory {
class Reservation
{
    bool active = true;

  public:
    Reservation() = default;
    Reservation(const Reservation &) = delete;
    Reservation &operator=(const Reservation &) = delete;
    explicit operator bool() const noexcept { return active; }
    void *reserve(std::size_t bytes) noexcept
    {
        return active && bytes ? std::malloc(bytes) : nullptr;
    }
    void unlock() noexcept { active = false; }
};
inline void release(void *address) noexcept { std::free(address); }
inline void debug(const wchar_t *message) noexcept { std::fputws(message, stderr); }
}}} // namespace dao::port::memory
