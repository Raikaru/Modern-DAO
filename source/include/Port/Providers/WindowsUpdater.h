#pragma once
#include "Port/UpdateService.h"
#include "Port/Providers/WindowsUpdaterChannel.h"
#include <windows.h>
#include <winsvc.h>

namespace dao { namespace port { namespace updater {
// One short-lived instance per start request. Keep the service name inside
// the adapter. The game only needs status, start and error reporting.
class Backend final : public Service
{
    SC_HANDLE owner = nullptr;
    SC_HANDLE service = nullptr;
    DWORD failure = 0;

    bool save(bool value)
    {
        if (!value)
            failure = ::GetLastError();
        return value;
    }
    static State translate(DWORD state)
    {
        switch (state)
        {
        case SERVICE_STOPPED: return State::Stopped;
        case SERVICE_STOP_PENDING: return State::Stopping;
        case SERVICE_START_PENDING: return State::Starting;
        case SERVICE_RUNNING: return State::Running;
        default: return State::Other;
        }
    }

  public:
    Backend() = default;
    Backend(const Backend &) = delete;
    Backend &operator=(const Backend &) = delete;
    ~Backend() override
    {
        if (service)
            ::CloseServiceHandle(service);
        if (owner)
            ::CloseServiceHandle(owner);
    }
    bool installed()
    {
        if (!manager())
            return false;
        const auto handle = ::OpenServiceW(owner, L"DAUpdaterSvc", SERVICE_QUERY_STATUS);
        if (!save(handle != nullptr))
            return false;
        ::CloseServiceHandle(handle);
        return true;
    }
    Connection createChannel(unsigned &error) { return WindowsChannel::create(error); }
    bool manager() override
    {
        if (!owner)
            owner = ::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        return save(owner != nullptr);
    }
    bool open() override
    {
        if (!service)
            service = ::OpenServiceW(owner, L"DAUpdaterSvc", SERVICE_QUERY_STATUS | SERVICE_START);
        return save(service != nullptr);
    }
    bool query(Status &status) override
    {
        SERVICE_STATUS_PROCESS data{};
        DWORD needed{};
        if (!save(::QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, reinterpret_cast<BYTE *>(&data),
                                         sizeof(data), &needed) != FALSE))
            return false;
        status = {translate(data.dwCurrentState), unsigned(data.dwCurrentState), unsigned(data.dwWin32ExitCode),
                  unsigned(data.dwCheckPoint), Tick(data.dwWaitHint)};
        return true;
    }
    bool start() override { return save(::StartServiceW(service, 0, nullptr) != FALSE); }
    unsigned error() const override { return failure; }
};
}}} // namespace dao::port::updater
