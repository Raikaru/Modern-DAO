#pragma once
#include "Port/Input.h"
#include "Port/Window.h"
#include <SDL_events.h>
#include <SDL_version.h>
#include <SDL_video.h>
#include <cmath>
#include <mutex>

namespace dao { namespace port { namespace input {
namespace sdl {
// The profile stores physical PC scan codes. SDL key symbols depend on
// the active layout, so use the physical scancode for all game bindings.
// Text and IME events stay with the window loop.
constexpr unsigned scan(SDL_Scancode key)
{
    if (key >= SDL_SCANCODE_A && key <= SDL_SCANCODE_Z)
    {
        constexpr unsigned char letters[] = {
            0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
            0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c
        };
        return letters[key - SDL_SCANCODE_A];
    }
    if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_0)
        return 2 + key - SDL_SCANCODE_1;
    if (key >= SDL_SCANCODE_F1 && key <= SDL_SCANCODE_F10)
        return 0x3b + key - SDL_SCANCODE_F1;
    if (key >= SDL_SCANCODE_F11 && key <= SDL_SCANCODE_F12)
        return 0x57 + key - SDL_SCANCODE_F11;
    if (key >= SDL_SCANCODE_F13 && key <= SDL_SCANCODE_F15)
        return 0x64 + key - SDL_SCANCODE_F13;
    if (key >= SDL_SCANCODE_KP_1 && key <= SDL_SCANCODE_KP_9)
    {
        constexpr unsigned char keypad[] = {0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48, 0x49};
        return keypad[key - SDL_SCANCODE_KP_1];
    }
    switch (key)
    {
    case SDL_SCANCODE_ESCAPE: return 0x01;
    case SDL_SCANCODE_MINUS: return 0x0c;
    case SDL_SCANCODE_EQUALS: return 0x0d;
    case SDL_SCANCODE_BACKSPACE: return 0x0e;
    case SDL_SCANCODE_TAB: return 0x0f;
    case SDL_SCANCODE_LEFTBRACKET: return 0x1a;
    case SDL_SCANCODE_RIGHTBRACKET: return 0x1b;
    case SDL_SCANCODE_RETURN: return 0x1c;
    case SDL_SCANCODE_LCTRL: return 0x1d;
    case SDL_SCANCODE_SEMICOLON: return 0x27;
    case SDL_SCANCODE_APOSTROPHE: return 0x28;
    case SDL_SCANCODE_GRAVE: return 0x29;
    case SDL_SCANCODE_LSHIFT: return 0x2a;
    case SDL_SCANCODE_NONUSHASH:
    case SDL_SCANCODE_BACKSLASH: return 0x2b;
    case SDL_SCANCODE_COMMA: return 0x33;
    case SDL_SCANCODE_PERIOD: return 0x34;
    case SDL_SCANCODE_SLASH: return 0x35;
    case SDL_SCANCODE_RSHIFT: return 0x36;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x37;
    case SDL_SCANCODE_LALT: return 0x38;
    case SDL_SCANCODE_SPACE: return 0x39;
    case SDL_SCANCODE_CAPSLOCK: return 0x3a;
    case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45;
    case SDL_SCANCODE_SCROLLLOCK: return 0x46;
    case SDL_SCANCODE_KP_MINUS: return 0x4a;
    case SDL_SCANCODE_KP_PLUS: return 0x4e;
    case SDL_SCANCODE_KP_0: return 0x52;
    case SDL_SCANCODE_KP_PERIOD: return 0x53;
    case SDL_SCANCODE_NONUSBACKSLASH: return 0x56;
    case SDL_SCANCODE_KP_EQUALS: return 0x8d;
    case SDL_SCANCODE_KP_ENTER: return 0x9c;
    case SDL_SCANCODE_RCTRL: return 0x9d;
    case SDL_SCANCODE_KP_COMMA: return 0xb3;
    case SDL_SCANCODE_KP_DIVIDE: return 0xb5;
    case SDL_SCANCODE_PRINTSCREEN: return printScreen;
    case SDL_SCANCODE_RALT: return 0xb8;
    case SDL_SCANCODE_PAUSE: return 0xc5;
    case SDL_SCANCODE_HOME: return 0xc7;
    case SDL_SCANCODE_UP: return 0xc8;
    case SDL_SCANCODE_PAGEUP: return 0xc9;
    case SDL_SCANCODE_LEFT: return 0xcb;
    case SDL_SCANCODE_RIGHT: return 0xcd;
    case SDL_SCANCODE_END: return 0xcf;
    case SDL_SCANCODE_DOWN: return 0xd0;
    case SDL_SCANCODE_PAGEDOWN: return 0xd1;
    case SDL_SCANCODE_INSERT: return 0xd2;
    case SDL_SCANCODE_DELETE: return 0xd3;
    case SDL_SCANCODE_LGUI: return 0xdb;
    case SDL_SCANCODE_RGUI: return 0xdc;
    case SDL_SCANCODE_APPLICATION: return 0xdd;
    default: return 0;
    }
}

constexpr unsigned mouseIndex(unsigned button)
{
    // DAO numbers Left, Right, Middle. SDL numbers Left, Middle, Right.
    return button == SDL_BUTTON_RIGHT ? 1 : button == SDL_BUTTON_MIDDLE ? 2 : button - 1;
}

// The SDL event loop owns its queue. Observing it preserves focus, text,
// quit and controller events for other consumers. An event watch can run
// on the posting thread, so store only value types under a short lock.
class CaptureDevices final : public Devices
{
    struct Queue
    {
        std::array<Change, 1024> items;
        unsigned count = 0;
        bool lost = false;
        void clear(bool loss) { count = 0; lost = loss; }
    };
    const Uint32 windowId;
    std::mutex mutex;
    Queue keyboard, mouse;
    Keys keys{};
    Buttons buttons{};
    bool focused;
    Uint32 sequence = 0;
    double wheel = 0;

    Queue &queue(Device device) { return device == Device::Keyboard ? keyboard : mouse; }

    void lose(Queue &batch)
    {
        batch.clear(true);
        if (&batch == &keyboard)
            keys.fill(false);
        else
        {
            buttons.fill(false);
            wheel = 0;
        }
    }
    void append(Queue &batch, Change item)
    {
        if (batch.count == batch.items.size())
        {
            // Report a loss so the engine releases held controls. Truncating
            // the queue could leave a movement key or mouse button stuck.
            lose(batch);
            return;
        }
        batch.items[batch.count++] = item;
    }
    void record(const SDL_Event &event)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (event.type == SDL_WINDOWEVENT && event.window.windowID == windowId)
        {
            switch (event.window.event)
            {
            case SDL_WINDOWEVENT_FOCUS_GAINED: focused = true; break;
            case SDL_WINDOWEVENT_FOCUS_LOST:
            case SDL_WINDOWEVENT_MINIMIZED:
            case SDL_WINDOWEVENT_HIDDEN:
            case SDL_WINDOWEVENT_CLOSE:
                focused = false;
                lose(keyboard);
                lose(mouse);
                break;
            }
        }
        if (!focused)
            return;

        const Stamp stamp{event.common.timestamp, ++sequence};
        switch (event.type)
        {
        case SDL_KEYDOWN:
        case SDL_KEYUP:
            if (event.key.windowID == windowId && !event.key.repeat)
            {
                const unsigned index = scan(event.key.keysym.scancode);
                if (!index)
                    break;
                keys[index] = event.type == SDL_KEYDOWN;
                append(keyboard, {Control::Key, index, int(keys[index]), stamp});
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (event.button.windowID == windowId)
            {
                const unsigned index = mouseIndex(event.button.button);
                if (index >= buttons.size())
                    break;
                buttons[index] = event.type == SDL_MOUSEBUTTONDOWN;
                append(mouse, {Control::Button, index, int(buttons[index]), stamp});
            }
            break;
        case SDL_MOUSEMOTION:
            if (event.motion.windowID == windowId)
            {
                if (event.motion.xrel)
                    append(mouse, {Control::Horizontal, 0, event.motion.xrel, stamp});
                if (event.motion.yrel)
                    append(mouse, {Control::Vertical, 0, event.motion.yrel, stamp});
            }
            break;
        case SDL_MOUSEWHEEL:
            if (event.wheel.windowID == windowId)
            {
                const auto &value = event.wheel;
                double movement = value.preciseY != 0 ? double(value.preciseY) : double(value.y);
                if (!std::isfinite(movement) || std::fabs(movement) > 1024)
                    break;
                wheel += value.direction == SDL_MOUSEWHEEL_FLIPPED ? -movement : movement;
                const int steps = static_cast<int>(wheel);
                if (steps)
                {
                    wheel -= steps;
                    append(mouse, {Control::Wheel, 0, steps, stamp});
                }
            }
            break;
        }
    }
    static int SDLCALL observe(void *context, SDL_Event *event)
    {
        static_cast<CaptureDevices *>(context)->record(*event);
        return 1;
    }

  public:
    explicit CaptureDevices(SDL_Window *window)
        : windowId(SDL_GetWindowID(window)), focused((SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0)
    {
        if (focused)
        {
            int count = 0;
            const auto *down = SDL_GetKeyboardState(&count);
            for (int i = 0; down && i < count; ++i)
                if (down[i])
                    if (const unsigned index = scan(static_cast<SDL_Scancode>(i)))
                        keys[index] = true;
            const auto mask = SDL_GetMouseState(nullptr, nullptr);
            for (unsigned i = 1; i <= buttons.size(); ++i)
                buttons[mouseIndex(i)] = (mask & SDL_BUTTON(i)) != 0;
        }
        SDL_AddEventWatch(observe, this);
    }
    ~CaptureDevices() override { SDL_DelEventWatch(observe, this); }
    bool acquire(Device device) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (focused)
            queue(device).lost = false;
        return focused;
    }
    void discard(Device device) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        queue(device).count = 0;
        if (device == Device::Mouse)
            wheel = 0;
    }
    Result read(Device device, Changes &changes) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto &batch = queue(device);
        changes.clear();
        if (!focused || batch.lost)
            return Result::Lost;
        changes.assign(batch.items.begin(), batch.items.begin() + batch.count);
        batch.count = 0;
        return Result::Ready;
    }
    Result snapshot(Keys &out) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!focused || keyboard.lost)
            return Result::Lost;
        out = keys;
        return Result::Ready;
    }
    Result snapshot(Buttons &out) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!focused || mouse.lost)
            return Result::Lost;
        out = buttons;
        return Result::Ready;
    }
};
} // namespace sdl

// The caller owns the SDL window and pumps events before polling the game.
// Destroy the capture before the window and before shutting SDL down.
inline Capture open(window::Surface surface)
{
    auto *window = static_cast<SDL_Window *>(surface);
    if (!window || !SDL_GetWindowID(window))
        return {};
    return std::make_unique<sdl::CaptureDevices>(window);
}
}}} // namespace dao::port::input
