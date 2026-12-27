#pragma once
#include <cstdint>

namespace dao { namespace port { namespace window {
// The owning platform creates and destroys the surface. Callers can present
// it or request bounds, but must never dereference the borrowed token.
using Surface = void *;
struct Point { int x, y; };
struct Bounds
{
    int left, top, right, bottom;
    constexpr int width() const { return right - left; }
    constexpr int height() const { return bottom - top; }
};

constexpr Point centered(Bounds available, int width, int height)
{
    return {available.left + (available.width() - width) / 2,
            available.top + (available.height() - height) / 2};
}

constexpr int edge(int coordinate, int extent)
{
    return coordinate <= 0 ? -1 : coordinate >= extent - 1 ? 1 : 0;
}

constexpr Bounds clientOnScreen(Bounds outer, Bounds client)
{
    const int border = (outer.width() - client.width()) / 2;
    return {outer.left + border, outer.bottom - border - client.height(),
            outer.right - border, outer.bottom - border};
}

constexpr Bounds pixel(Bounds client, Point point)
{
    return {client.left + point.x, client.top + point.y, client.left + point.x + 1, client.top + point.y + 1};
}

struct Mode
{
    unsigned width, height;
    bool quarterTurn;
};

inline float aspectRatio(Mode screen, unsigned width, unsigned height)
{
    if (!width || !height || !screen.width || !screen.height)
        return 1.0f;
    const float x = static_cast<float>(screen.width) / width;
    const float y = static_cast<float>(screen.height) / height;
    return screen.quarterTurn ? y / x : x / y;
}

enum class Area { Client, Outer, Desktop };
struct Quit { bool requested; int code; };

class Display
{
  public:
    virtual ~Display() = default;
    virtual Quit pump(Surface filter = nullptr) = 0;
    virtual bool bounds(Surface surface, Area area, Bounds &result) = 0;
    virtual std::uint32_t style(Surface surface) = 0;
    virtual void restoreStyle(Surface surface, bool windowed, std::uint32_t style) = 0;
    virtual Mode desktopMode() = 0;
    virtual Bounds frame(int width, int height, std::uint32_t style, bool applicationWindow) = 0;
    virtual bool resize(Surface surface, int width, int height) = 0;
    virtual void move(Surface surface, Point position) = 0;
    virtual void visible(Surface surface, bool show) = 0;
    virtual void showNormal(Surface surface) = 0;
    virtual void activate(Surface surface) = 0;
    virtual void title(Surface surface, const wchar_t *text) = 0;
    virtual bool pointer(Surface surface, Point &client) = 0;
    virtual bool warp(Surface surface, Point client) = 0;
    virtual bool clip(const Bounds *area) = 0;
    virtual bool clipping(Bounds &area) = 0;
    virtual void cursorVisible(bool show) = 0;
};

inline bool positionWindow(Display &host, Surface surface, int width, int height)
{
    Bounds screen{};
    if (!host.bounds(nullptr, Area::Desktop, screen))
        return false;
    host.move(surface, centered(screen, width, height));
    return true;
}

inline bool clientArea(Display &host, Surface surface, Bounds &out)
{
    Bounds outer{}, client{};
    if (!host.bounds(surface, Area::Outer, outer) || !host.bounds(surface, Area::Client, client))
        return false;
    out = clientOnScreen(outer, client);
    return true;
}
}}} // namespace dao::port::window
