#pragma once
#include <memory>

namespace dao { namespace port {
// The command line is already quoted by the caller. Providers must not invoke
// a shell, retain the caller's strings, or post a quit message on failure.
// Interprocess locks protect a running instance and shared user data.
// Use balanced acquisitions on the same thread, then destroy the owner.
class NamedMutex
{
  public:
    virtual ~NamedMutex() = default;
    virtual bool tryLock() = 0;
    virtual void unlock() = 0;
};
using ProcessLock = std::unique_ptr<NamedMutex>;

class Application
{
  public:
    virtual ~Application() = default;
    virtual bool launch(const wchar_t *image, const wchar_t *commandLine) = 0;
    virtual void requestQuit() = 0;
};

inline bool launch(Application &host, const wchar_t *image, const wchar_t *commandLine, bool quitAfterLaunch)
{
    if (!image || !*image || !commandLine || !host.launch(image, commandLine))
        return false;
    if (quitAfterLaunch)
        host.requestQuit();
    return true;
}
}} // namespace dao::port
