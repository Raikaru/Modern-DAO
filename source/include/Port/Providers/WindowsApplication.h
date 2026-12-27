#pragma once
#include "Port/Application.h"
#include <cwchar>
#include <process.h>
#include <vector>
#include <windows.h>

namespace dao { namespace port {
class WindowsNamedMutex final : public NamedMutex
{
    HANDLE mutex;

  public:
    explicit WindowsNamedMutex(HANDLE handle) : mutex(handle) {}
    ~WindowsNamedMutex() override { ::CloseHandle(mutex); }
    bool tryLock() override
    {
        const auto result = ::WaitForSingleObject(mutex, 0);
        // Both results transfer ownership to this thread.
        return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    void unlock() override { ::ReleaseMutex(mutex); }
};

inline ProcessLock openMutex(const wchar_t *name)
{
    if (!name || !*name)
        return {};
    HANDLE mutex = ::CreateMutexW(nullptr, FALSE, name);
    if (!mutex)
        return {};
    try
    {
        return ProcessLock(new WindowsNamedMutex(mutex));
    }
    catch (...)
    {
        ::CloseHandle(mutex);
        throw;
    }
}

// The legacy updater takes one argument and replaces the running program.
inline void replaceProcess(const char *image, const char *argument)
{
    ::_execl(image, image, argument, static_cast<const char *>(nullptr));
}

class WindowsApplication final : public Application
{
  public:
    bool launch(const wchar_t *image, const wchar_t *commandLine) override
    {
        // CreateProcessW may write to the supplied command line.
        std::vector<wchar_t> writable(commandLine, commandLine + std::wcslen(commandLine) + 1);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!::CreateProcessW(image, writable.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr,
                              &startup, &process))
            return false;
        ::CloseHandle(process.hThread);
        ::CloseHandle(process.hProcess);
        return true;
    }

    void requestQuit() override { ::PostQuitMessage(0); }
};

inline Application &application()
{
    static WindowsApplication host;
    return host;
}
}} // namespace dao::port
