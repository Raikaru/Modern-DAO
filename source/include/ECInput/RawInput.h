#pragma once
#include "IRawInput.h"
#include "Port/Input.h"
#include "Port/Window.h"

namespace ECInput
{
// Scaleform consumes text separately from bindable physical keys.
struct TypedCharacter
{
    wchar_t value;
};
struct WindowKeyEvent
{
    unsigned int keyCode;
    unsigned int state;
    unsigned int modifiers;
    unsigned char character;
};

class RawInput final : public IRawInput
{
  public:
    RawInput();
    void Poll(ECBase::ECDynArray<Event> *events) override;
    void GetInputState(InputWord *word, Input::StateAnswer *out) override;
    bool Acquire() override;

    void SetPendingEvent(Event event)
    {
        pendingEvent = event;
        pendingEventSet = true;
    }
    void SkipKeyboardBatch() { skipKeyboardRead = true; }
    void SetCursorInside(bool inside) { cursorInside = inside; }
    void SetHeldCursorPoint(dao::port::window::Point point) { cursor = point; }
    dao::port::window::Point CursorPosition() const { return cursor; }
    unsigned GetModifierMask() const { return dao::port::input::modifiers(state.keys); }
    void AddTypedCharacter(TypedCharacter character) { typedCharacters.push_back(character); }
    void QueueEvent(WindowKeyEvent event) { windowKeyEvents.push_back(event); }
    const ECBase::ECDynArray<TypedCharacter> &GetTypedCharacters() const { return typedCharacters; }
    const ECBase::ECDynArray<WindowKeyEvent> &GetWindowKeyEvents() const { return windowKeyEvents; }
    void ClearTypedInput();

  private:
    dao::port::input::Capture devices;
    dao::port::input::State state;
    dao::port::window::Point cursor{}, previousCursor{};
    bool skipKeyboardRead = false;
    bool cursorInside = true;
    bool pendingEventSet = false;
    Event pendingEvent;
    ECBase::ECDynArray<TypedCharacter> typedCharacters;
    ECBase::ECDynArray<WindowKeyEvent> windowKeyEvents;
};
} // namespace ECInput
