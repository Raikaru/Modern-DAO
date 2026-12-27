#pragma once

namespace dao { namespace port {
// The command line is already quoted by the caller. Providers must not invoke
// a shell, retain the caller's strings, or post a quit message on failure.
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
