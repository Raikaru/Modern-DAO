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
    virtual void warning(const wchar_t *message, const wchar_t *title) = 0;
    virtual bool openWebPage(const wchar_t *url) = 0;
};

// The game exposes web links through the shell. Only hand the operating
// system an HTTP(S) address, never a local path or another URI scheme.
inline bool webAddress(const wchar_t *url) noexcept
{
    if (!url)
        return false;
    for (const wchar_t *p = L"http"; *p; ++p, ++url)
        if (*url != *p && *url != *p - L'a' + L'A')
            return false;
    if (*url == L's' || *url == L'S')
        ++url;
    if (url[0] != L':' || url[1] != L'/' || url[2] != L'/' || !url[3] ||
        url[3] == L'/' || url[3] == L'#' || url[3] == L'?')
        return false;
    for (url += 3; *url; ++url)
        if (*url <= L' ' || *url == L'"' || *url == L'\\')
            return false;
    return true;
}

inline bool launch(Application &host, const wchar_t *image, const wchar_t *commandLine, bool quitAfterLaunch)
{
    if (!image || !*image || !commandLine || !host.launch(image, commandLine))
        return false;
    if (quitAfterLaunch)
        host.requestQuit();
    return true;
}
}} // namespace dao::port
