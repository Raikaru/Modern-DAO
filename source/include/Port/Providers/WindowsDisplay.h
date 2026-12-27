#pragma once
#include "Port/Window.h"
#include <windows.h>

namespace dao { namespace port { namespace window {
class WindowsDisplay final : public Display
{
    static HWND native(Surface surface) { return static_cast<HWND>(surface); }
    static Bounds from(const RECT &r)
    {
        return {int(r.left), int(r.top), int(r.right), int(r.bottom)};
    }

  public:
    Quit pump(Surface filter = nullptr) override
    {
        MSG msg{};
        while (::PeekMessageW(&msg, native(filter), 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                const int code = static_cast<int>(msg.wParam);
                // A filtered splash-screen pump must leave the quit request
                // for the main loop, which owns worker shutdown.
                if (filter)
                    ::PostQuitMessage(code);
                return {true, code};
            }
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }
        return {false, 0};
    }
    bool bounds(Surface surface, Area area, Bounds &result) override
    {
        RECT rectangle{};
        const HWND handle = area == Area::Desktop ? ::GetDesktopWindow() : native(surface);
        const BOOL ok = area == Area::Outer ? ::GetWindowRect(handle, &rectangle)
                                            : ::GetClientRect(handle, &rectangle);
        if (!ok)
            return false;
        result = from(rectangle);
        return true;
    }
    std::uint32_t style(Surface surface) override
    {
        return static_cast<std::uint32_t>(::GetWindowLongW(native(surface), GWL_STYLE));
    }
    void restoreStyle(Surface surface, bool windowed, std::uint32_t previous) override
    {
        const auto styleBits = windowed ? previous : (WS_POPUP | WS_VISIBLE | WS_SYSMENU);
        ::SetWindowLongW(native(surface), GWL_STYLE, static_cast<LONG>(styleBits));
    }
    Mode desktopMode() override
    {
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        const DWORD size = DM_PELSWIDTH | DM_PELSHEIGHT;
        if (!::EnumDisplaySettingsW(nullptr, ENUM_REGISTRY_SETTINGS, &mode) || (mode.dmFields & size) != size)
            return {};
        const bool rotated = (mode.dmFields & DM_DISPLAYORIENTATION) &&
                             (mode.dmDisplayOrientation == DMDO_90 || mode.dmDisplayOrientation == DMDO_270);
        return {mode.dmPelsWidth, mode.dmPelsHeight, rotated};
    }
    Bounds frame(int width, int height, std::uint32_t style, bool applicationWindow) override
    {
        RECT r{0, 0, width, height};
        if (!::AdjustWindowRectEx(&r, style, FALSE, applicationWindow ? WS_EX_APPWINDOW : 0))
            return {0, 0, width, height};
        return from(r);
    }
    bool resize(Surface surface, int width, int height) override
    {
        if (!surface || width <= 0 || height <= 0)
            return false;
        return ::SetWindowPos(native(surface), HWND_NOTOPMOST, 0, 0, width, height,
                              SWP_ASYNCWINDOWPOS | SWP_NOMOVE) != FALSE;
    }
    void move(Surface surface, Point p) override
    {
        ::SetWindowPos(native(surface), HWND_NOTOPMOST, p.x, p.y, 0, 0, SWP_NOSIZE);
    }
    void visible(Surface surface, bool show) override
    {
        ::ShowWindow(native(surface), show ? SW_SHOW : SW_HIDE);
    }
    void showNormal(Surface surface) override { ::ShowWindow(native(surface), SW_SHOWNORMAL); }
    void activate(Surface surface) override { ::SetForegroundWindow(native(surface)); }
    void title(Surface surface, const wchar_t *text) override { ::SetWindowTextW(native(surface), text); }
    bool pointer(Surface surface, Point &client) override
    {
        POINT pt{};
        if (!::GetCursorPos(&pt) || !::ScreenToClient(native(surface), &pt))
            return false;
        client = {int(pt.x), int(pt.y)};
        return true;
    }
    bool warp(Surface surface, Point client) override
    {
        POINT pt{client.x, client.y};
        return ::ClientToScreen(native(surface), &pt) && ::SetCursorPos(pt.x, pt.y);
    }
    bool clip(const Bounds *area) override
    {
        if (!area)
            return ::ClipCursor(nullptr) != FALSE;
        RECT r{area->left, area->top, area->right, area->bottom};
        return ::ClipCursor(&r) != FALSE;
    }
    bool clipping(Bounds &area) override
    {
        RECT r{};
        if (!::GetClipCursor(&r))
            return false;
        area = from(r);
        return true;
    }
    void cursorVisible(bool show) override { ::ShowCursor(show ? TRUE : FALSE); }
};

inline Display &display()
{
    static WindowsDisplay windows;
    return windows;
}
}}} // namespace dao::port::window
