#pragma once
#include "Port/Application.h"
#include <cwchar>
#include <vector>
#include <windows.h>

namespace dao { namespace port {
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
