#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace dao { namespace port { namespace input {
// Bindings in the game profile use PC scan codes and mouse codes 12..23.
// A backend maps hardware events into this convention before polling returns.
// A Stamp always belongs to a real event, or is zero for a synthetic release.
enum class Device { Keyboard, Mouse };
enum class Control { Key, Button, Horizontal, Vertical, Wheel };
enum class Result { Ready, Lost, Failed };
enum class Action : unsigned { Up = 0x10000, Down = 0x20000, DoubleClick = 0x30000,
                               Motion = 0x40000, Scroll = 0x50000 };
struct Stamp
{
    std::uint32_t time;
    std::uint32_t sequence;
};
struct Change
{
    Control control;
    unsigned index; // key scan code or a zero-based physical button
    int value;      // 1/0, signed relative motion or signed whole wheel ticks
    Stamp stamp;
};
using Changes = std::vector<Change>;
using Keys = std::array<bool, 256>;
using Buttons = std::array<bool, 8>;
constexpr unsigned printScreen = 0xb7;
constexpr unsigned firstButton = 12, relativeX = 20, relativeY = 21, scrollUp = 22, scrollDown = 23;
constexpr unsigned shift = 0x100000, control = 0x200000, alt = 0x400000;

class Devices
{
  public:
    virtual ~Devices() = default;
    virtual bool acquire(Device device) = 0;
    virtual void discard(Device device) = 0;
    virtual Result read(Device device, Changes &changes) = 0;
    virtual Result snapshot(Keys &keys) = 0;
    virtual Result snapshot(Buttons &buttons) = 0;
};
using Capture = std::unique_ptr<Devices>;

constexpr unsigned modifier(unsigned key)
{
    return key == 0x2a || key == 0x36 ? shift :
           key == 0x1d || key == 0x9d ? control :
           key == 0x38 || key == 0xb8 ? alt : 0;
}
inline unsigned modifiers(const Keys &keys)
{
    return ((keys[0x2a] || keys[0x36]) ? shift : 0u) |
           ((keys[0x1d] || keys[0x9d]) ? control : 0u) |
           ((keys[0x38] || keys[0xb8]) ? alt : 0u);
}
constexpr unsigned button(unsigned index, bool swap)
{
    return firstButton + (swap && index < 2 ? 1 - index : index);
}

struct Command
{
    Device device;
    unsigned code;
    unsigned mask;
    Action action;
    Stamp stamp;
};

// State lives per player input source. The engine translates commands to
// InputWord. The backend knows neither about that type nor the game options.
class State
{
    struct Click
    {
        std::uint32_t time = 0;
        bool pending = false;
        Action press(std::uint32_t now)
        {
            const bool twice = pending && now - time < 200;
            time = now;
            pending = !twice;
            return twice ? Action::DoubleClick : Action::Down;
        }
    };
    std::array<Click, 8> clicks{};
    Changes changes;
    unsigned mouseModifiers = 0;

    template<class Emit> void heldKeys(unsigned mask, Action action, Emit emit) const
    {
        for (unsigned i = 0; i < keys.size(); ++i)
            if (keys[i] && !modifier(i))
                emit(Command{Device::Keyboard, i, mask, action, {}});
    }
    template<class Emit> void heldButtons(unsigned mask, Action action, bool swap, Emit emit) const
    {
        for (unsigned i = 0; i < buttons.size(); ++i)
            if (buttons[i])
                emit(Command{Device::Mouse, button(i, swap), mask, action, {}});
    }

  public:
    Keys keys{};
    Buttons buttons{};
    bool mouseReady = false;
    int dx = 0, dy = 0;

    void refresh(Devices &devices)
    {
        if (devices.snapshot(keys) == Result::Lost)
            devices.acquire(Device::Keyboard);
        const auto result = devices.snapshot(buttons);
        mouseReady = result == Result::Ready;
        if (result == Result::Lost)
            devices.acquire(Device::Mouse);
    }
    template<class Emit> void keyboard(Devices &devices, bool &skip, Emit emit)
    {
        changes.clear();
        const auto result = devices.read(Device::Keyboard, changes);
        unsigned mask = modifiers(keys);
        // Window activation can deliver a key twice. Suppress only its first
        // buffered batch. An empty successful read also clears this flag.
        const bool drop = skip && !changes.empty();
        if (result == Result::Ready)
            skip = false;
        if (result != Result::Ready || drop)
        {
            heldKeys(mask, Action::Up, emit);
            keys.fill(false);
            if (result == Result::Lost)
                devices.acquire(Device::Keyboard);
            return;
        }
        for (const Change &change : changes)
        {
            if (change.control != Control::Key || change.index >= keys.size())
                continue;
            const bool down = change.value != 0;
            keys[change.index] = down;
            if (modifier(change.index))
            {
                // A held key changes its binding as the modifier changes.
                heldKeys(mask, Action::Up, emit);
                mask = modifiers(keys);
                heldKeys(mask, Action::Down, emit);
            }
            else
                emit(Command{Device::Keyboard, change.index, mask, down ? Action::Down : Action::Up, change.stamp});
        }
    }

    template<class Emit> void mouse(Devices &devices, bool inside, bool swap, Emit emit)
    {
        dx = dy = 0;
        if (!inside)
        {
            devices.discard(Device::Mouse);
            return;
        }
        const unsigned mask = modifiers(keys);
        if (mask != mouseModifiers)
        {
            heldButtons(mouseModifiers, Action::Up, swap, emit);
            heldButtons(mask, Action::Down, swap, emit);
            mouseModifiers = mask;
        }
        changes.clear();
        const auto result = devices.read(Device::Mouse, changes);
        if (result != Result::Ready)
        {
            heldButtons(mask, Action::Up, swap, emit);
            buttons.fill(false);
            clicks.fill(Click{});
            if (result == Result::Lost && devices.acquire(Device::Mouse))
                devices.discard(Device::Mouse);
            return;
        }

        // Aggregate relative motion once per axis and preserve the stamp of
        // the last contributing event. Buttons and wheel clicks stay ordered.
        const Change *x = nullptr, *y = nullptr;
        for (const Change &change : changes)
        {
            switch (change.control)
            {
            case Control::Horizontal:
                dx = static_cast<int>(static_cast<unsigned>(dx) + change.value);
                x = &change;
                break;
            case Control::Vertical:
                dy = static_cast<int>(static_cast<unsigned>(dy) + change.value);
                y = &change;
                break;
            case Control::Wheel:
                for (int n = change.value; n != 0; n += n < 0 ? 1 : -1)
                    emit(Command{Device::Mouse, n > 0 ? scrollUp : scrollDown, 0, Action::Scroll, change.stamp});
                break;
            case Control::Button:
                if (change.index < buttons.size())
                {
                    const auto action = change.value ? clicks[change.index].press(change.stamp.time) : Action::Up;
                    emit(Command{Device::Mouse, button(change.index, swap), mask, action, change.stamp});
                }
                break;
            case Control::Key:
                break;
            }
        }
        if (x)
            emit(Command{Device::Mouse, relativeX, 0, Action::Motion, x->stamp});
        if (y)
            emit(Command{Device::Mouse, relativeY, 0, Action::Motion, y->stamp});
    }
};
}}} // namespace dao::port::input
