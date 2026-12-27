#pragma once
#include <windows.h>

namespace dao { namespace port { namespace threads {
using Handle = HANDLE;
using Id = DWORD;
inline Id current() { return ::GetCurrentThreadId(); }

// Prefer the documented OS service. Older Windows versions can omit names.
// This avoids carrying a debugger-specific, pointer-sized exception record in the game.
inline void describe(Id id, const char *name)
{
    if (!name || !*name)
        return;
    using Describe = HRESULT (WINAPI *)(HANDLE, PCWSTR);
    const auto kernel = ::GetModuleHandleW(L"kernel32.dll");
    auto set = kernel ? reinterpret_cast<Describe>(::GetProcAddress(kernel, "SetThreadDescription")) : nullptr;
    if (!set)
        return;
    wchar_t text[256]{};
    if (!::MultiByteToWideChar(CP_ACP, 0, name, -1, text, 256))
        return;
    const bool self = id == 0xffffffffu || id == current();
    HANDLE thread = self ? ::GetCurrentThread() : ::OpenThread(THREAD_SET_INFORMATION, FALSE, id);
    if (thread)
    {
        set(thread, text);
        if (!self)
            ::CloseHandle(thread);
    }
}

template <int (*Run)(void *)>
DWORD WINAPI entry(LPVOID context)
{
    return static_cast<DWORD>(Run(context));
}

template <int (*Run)(void *)>
Handle start(void *context, bool suspended, Id &id)
{
    return ::CreateThread(nullptr, 0, &entry<Run>, context, suspended ? CREATE_SUSPENDED : 0, &id);
}
inline bool resume(Handle worker)
{
    return worker && ::ResumeThread(worker) != static_cast<DWORD>(-1);
}
inline bool wait(Handle worker, unsigned ms)
{
    return worker && ::WaitForSingleObject(worker, ms) == WAIT_OBJECT_0;
}
inline void close(Handle worker)
{
    if (worker)
        ::CloseHandle(worker);
}

inline unsigned availableProcessors()
{
    DWORD_PTR process = 0, system = 0;
    if (!::GetProcessAffinityMask(::GetCurrentProcess(), &process, &system) || !process)
        return 1;
    unsigned count = 0;
    while (process)
    {
        process &= process - 1;
        ++count;
    }
    return count;
}
inline void pinSingleProcessor()
{
    DWORD_PTR process = 0, system = 0;
    const HANDLE self = ::GetCurrentProcess();
    if (::GetProcessAffinityMask(self, &process, &system) && process)
        ::SetProcessAffinityMask(self, process & (~process + 1));
}
}}} // namespace dao::port::threads
