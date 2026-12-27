// Keep the original translation unit name in the build plan. Hardware
// capture and game bindings can now be compiled and tested independently.
#include "PCH/CorePCH.h"
#include "Math/MathEpsilon.h"
#include "Math/MathPi.h"
#include "KeyTexts.h"
#include "ECInput/RawInput.h"
#include "CClientOptions.h"
#include "EclipseGame.h"
#include "Port/InputProvider.h"

extern CClientOptions *g_ClientOptions;

namespace ECInput
{
namespace input = dao::port::input;

static input::Capture OpenDevices()
{
    auto *game = EclipseGame::Get();
    return game && game->platform ? input::open(game->platform->GetMainWindow()) : input::Capture{};
}

// 0x0087F890. Never poll half-created devices. Window events still work if
// the devices are temporarily unavailable during startup or a focus change.
RawInput::RawInput() : devices(OpenDevices()), typedCharacters(0), windowKeyEvents(0)
{
    typedCharacters.ReserveIfAboveSize(20);
    windowKeyEvents.ReserveIfAboveSize(20);
    if (devices)
        state.refresh(*devices);
}

// FUNCTION: 0x0087DF20
bool RawInput::Acquire()
{
    if (!devices)
        devices = OpenDevices();
    if (!devices)
        return false;
    const bool keyboard = devices->acquire(input::Device::Keyboard);
    const bool mouse = devices->acquire(input::Device::Mouse);
    return keyboard && mouse;
}

// FUNCTION: 0x0087E350
void RawInput::GetInputState(InputWord *word, Input::StateAnswer *out)
{
    const unsigned code = word->GetCode();
    switch (word->value & 0xf0000000)
    {
    case 0x10000000:
        // Unheld keys leave the answer available for another input device.
        if (!code || (code < state.keys.size() && state.keys[code]))
            out->SetBool(word->GetModifiers() == GetModifierMask());
        break;
    case 0x20000000:
        if (!state.mouseReady)
            return;
        if (code == input::relativeX)
            out->SetInt(state.dx);
        else if (code == input::relativeY)
            out->SetInt(state.dy);
        else if (code >= input::firstButton && code < input::firstButton + state.buttons.size())
        {
            const unsigned index = code - input::firstButton;
            const bool swap = g_ClientOptions->swapMouseButtons.Get() != 0;
            const auto physical = input::button(index, swap) - input::firstButton;
            out->SetBool(state.buttons[physical] && word->GetModifiers() == GetModifierMask());
        }
        break;
    case 0x30000000:
        if (word->value == InputWord().MakeAxis(0)->value)
            out->SetInt(cursor.x);
        else if (word->value == InputWord().MakeAxis(1)->value)
            out->SetInt(cursor.y);
        break;
    }
}

// FUNCTION: 0x0087EE60
void RawInput::ClearTypedInput()
{
    typedCharacters.Clear(false);
    windowKeyEvents.Clear(false);
}

// FUNCTION: 0x008804F0
void RawInput::Poll(ECBase::ECDynArray<Event> *events)
{
    auto emit = [events](const input::Command &command)
    {
        InputWord word, action;
        const auto value = static_cast<unsigned>(command.action);
        if (command.device == input::Device::Keyboard)
        {
            word.MakeKeyboard(command.code, command.mask);
            action.SetKeyboard(value);
        }
        else
        {
            word.MakeMouse(command.code, command.mask);
            action.SetMouse(value);
        }
        events->push_back(Event(&word, &action, command.stamp.time, command.stamp.sequence));
    };
    if (pendingEventSet)
    {
        events->push_back(pendingEvent);
        pendingEventSet = false;
    }
    if (devices)
        state.keyboard(*devices, skipKeyboardRead, emit);
    if (cursor.x != previousCursor.x)
        events->push_back(Event(InputWord().MakeAxis(0), InputWord().MakeAxis(0x10000), 0, 0));
    if (cursor.y != previousCursor.y)
        events->push_back(Event(InputWord().MakeAxis(1), InputWord().MakeAxis(0x10000), 0, 0));
    previousCursor = cursor;
    if (devices)
    {
        state.mouse(*devices, cursorInside, g_ClientOptions->swapMouseButtons.Get() != 0, emit);
        state.refresh(*devices);
    }
}
} // namespace ECInput
