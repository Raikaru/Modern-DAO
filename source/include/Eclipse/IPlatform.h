#pragma once
#include "Port/Window.h"
#include "ECBase/ECString.h"

class Rect;

namespace Eclipse
{
class IPlatform
{
  public:
    IPlatform();
    virtual ~IPlatform();
    virtual bool IsWindowActive();
    virtual bool CreateMainWindow();
    virtual bool DestroyMainWindow();
    virtual ::dao::port::window::Surface GetMainWindow(); // slot 4, borrowed window
    virtual void CreateSplashScreen();
    virtual bool PumpSplashScreenMessages();
    virtual void DestroySplashScreen();
    virtual void SetForegroundWindow();
    virtual void ShowMainWindow();
    virtual bool PumpMessages(int *exitCode);
    virtual void ClipCursorToWindow();
    virtual void UnclipCursor();
    virtual void HoldCursor();
    virtual void ReleaseCursor();
    virtual void SetCursorByName(const ECBase::ECString &name);
    virtual bool GetCursorEdge(int *out);
    virtual void SetCursorClientPosition(::dao::port::window::Point point);
    virtual void ApplyPendingDisplayMode();
    virtual Rect GetClientRect() = 0;
    virtual bool SetPendingDisplayMode(int a, int b, bool windowed);
    virtual bool IsSSESupported();
    virtual bool InitializePhysics() = 0;
    // slot 23: the executable's file version as a string, returned by value
    // (PlatformWin32's 0x004142C0; the add-in version checks
    // AddInItem::CheckGameVersion 0x00497570 and AddInRecord::CheckGameVersion
    // 0x005EDDE0 call it)
    virtual ECBase::ECString GetExecutableVersion();
};
} // namespace Eclipse
