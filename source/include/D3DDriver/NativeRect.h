#pragma once
#include "Port/Window.h"
#include <windows.h>

namespace D3DDriver
{
// D3D9 borrows optional rectangles just for the duration of an API call.
// Copy the coordinates explicitly, including the distinction between a
// null rectangle and a valid zero-sized rectangle.
class NativeRect
{
    RECT value{};
    bool present;

  public:
    explicit NativeRect(const ::dao::port::window::Bounds *bounds) : present(bounds != nullptr)
    {
        if (bounds)
            value = {bounds->left, bounds->top, bounds->right, bounds->bottom};
    }
    const RECT *get() const & { return present ? &value : nullptr; }
    const RECT *get() const && = delete;
};
} // namespace D3DDriver
