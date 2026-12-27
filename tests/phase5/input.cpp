#include "Port/Input.h"
#ifdef _WIN32
#include "Port/InputProvider.h"
#endif
#include <cstdio>
#include <cstdlib>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (false)

namespace input = dao::port::input;
using namespace input;

struct Playback final : Devices
{
    Result next = Result::Ready;
    Keys keyboard{};
    Buttons mouse{};
    Changes events;
    unsigned acquireKeys = 0, acquireMouse = 0, discards = 0;
    bool acquire(Device device) override
    {
        ++(device == Device::Keyboard ? acquireKeys : acquireMouse);
        return true;
    }
    void discard(Device device) override
    {
        CHECK(device == Device::Mouse);
        ++discards;
    }
    Result read(Device, Changes &out) override
    {
        out = events;
        return next;
    }
    Result snapshot(Keys &out) override { out = keyboard; return next; }
    Result snapshot(Buttons &out) override { out = mouse; return next; }
};

static void keyboard()
{
    Playback source;
    State state;
    std::vector<Command> queue;
    auto emit = [&](Command command) { queue.push_back(command); };
    bool skip = false;
    source.events = {{Control::Key, 17, 1, {70, 2}}, {Control::Key, 0x36, 1, {75, 4}},
                     {Control::Key, 17, 0, {90, 6}}, {Control::Key, 256, 1, {90, 7}}};
    state.keyboard(source, skip, emit);
    CHECK(queue.size() == 4);
    CHECK(queue[0].action == Action::Down && !queue[0].mask && queue[0].stamp.sequence == 2);
    CHECK(queue[1].action == Action::Up && !queue[1].mask && !queue[1].stamp.time);
    CHECK(queue[2].action == Action::Down && queue[2].mask == shift);
    CHECK(queue[3].action == Action::Up && queue[3].mask == shift && queue[3].stamp.time == 90);
    for (const auto &c : queue)
        CHECK(c.device == Device::Keyboard && c.code == 17);
    CHECK(!state.keys[17] && modifiers(state.keys) == shift);

    state.keys[17] = true;
    queue.clear();
    skip = true;
    state.keyboard(source, skip, emit);
    CHECK(!skip && !state.keys[17] && queue.size() == 1 && queue[0].action == Action::Up);
    skip = true;
    source.events.clear();
    state.keyboard(source, skip, emit);
    CHECK(!skip && queue.size() == 1);
    state.keys[18] = true;
    source.next = Result::Lost;
    state.keyboard(source, skip, emit);
    state.keyboard(source, skip, emit);
    CHECK(source.acquireKeys == 2 && queue.size() == 2 && queue.back().code == 18);
    for (unsigned sc : {0x2a, 0x1d, 0xb8})
        source.keyboard[sc] = true;
    source.next = Result::Ready;
    state.refresh(source);
    CHECK(modifiers(state.keys) == (shift | control | alt));
    CHECK(modifier(0x38) == alt && modifier(0x9d) == control && modifier(printScreen) == 0);
}

static void mouse()
{
    Playback source;
    State state;
    std::vector<Command> queue;
    auto emit = [&](Command command) { queue.push_back(command); };
    source.events = {{Control::Horizontal, 0, -4, {101, 1}}, {Control::Vertical, 0, 2, {102, 2}},
                     {Control::Horizontal, 0, -5, {103, 3}}, {Control::Wheel, 0, -2, {104, 4}},
                     {Control::Button, 0, 1, {105, 5}}, {Control::Button, 0, 0, {115, 6}},
                     {Control::Button, 0, 1, {186, 7}}, {Control::Button, 8, 1, {187, 8}}};
    state.mouse(source, true, true, emit);
    CHECK(queue.size() == 7 && state.dx == -9 && state.dy == 2);
    CHECK(queue[0].action == Action::Scroll && queue[0].code == scrollDown && queue[1].code == scrollDown);
    CHECK(queue[2].code == firstButton + 1 && queue[2].action == Action::Down);
    CHECK(queue[3].action == Action::Up && queue[4].action == Action::DoubleClick);
    CHECK(queue[5].code == relativeX && queue[5].stamp.time == 103 && queue[5].stamp.sequence == 3);
    CHECK(queue[6].code == relativeY && queue[6].stamp.time == 102 && queue[6].stamp.sequence == 2);
    for (const auto &c : queue)
        CHECK(c.device == Device::Mouse);
    queue.clear();
    source.events.clear();
    state.mouse(source, true, false, emit);
    CHECK(queue.empty() && !state.dx && !state.dy);

    source.keyboard[0x1d] = true;
    source.mouse[1] = true;
    state.refresh(source);
    CHECK(state.mouseReady && state.buttons[1]);
    state.mouse(source, true, true, emit);
    CHECK(queue.size() == 2 && queue[0].action == Action::Up && queue[0].code == firstButton);
    CHECK(queue[1].action == Action::Down && queue[1].mask == control);
    state.mouse(source, false, false, emit);
    CHECK(queue.size() == 2 && source.discards == 1);
    source.next = Result::Lost;
    state.mouse(source, true, false, emit);
    CHECK(queue.size() == 3 && queue[2].action == Action::Up && queue[2].mask == control);
    CHECK(source.discards == 2 && source.acquireMouse == 1);
    state.refresh(source);
    CHECK(!state.mouseReady && source.acquireKeys == 1 && source.acquireMouse == 2);

    queue.clear();
    source.next = Result::Ready;
    source.events = {{Control::Button, 7, 1, {0xfffffff0u, 8}}, {Control::Button, 7, 1, {5, 9}},
                     {Control::Button, 7, 1, {12, 10}}, {Control::Button, 7, 1, {212, 11}}};
    state.mouse(source, true, true, emit);
    CHECK(queue.size() == 4 && queue[0].code == 19);
    CHECK(queue[0].action == Action::Down && queue[1].action == Action::DoubleClick);
    CHECK(queue[2].action == Action::Down && queue[3].action == Action::Down);
}

#ifdef _WIN32
static void directInput()
{
    CHECK(!input::open(nullptr));
    auto surface = ::CreateWindowExW(0, L"STATIC", L"DAO input test", WS_POPUP, 0, 0, 96, 64,
                                     nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    CHECK(surface);
    for (int iteration = 0; iteration < 3; ++iteration)
    {
        auto devices = input::open(surface);
        CHECK(devices);
        // The hidden, unfocused window may not acquire the foreground devices.
        State state;
        state.refresh(*devices);
        Changes changes;
        devices->read(Device::Keyboard, changes);
        devices->discard(Device::Mouse);
    }
    CHECK(::DestroyWindow(surface));
}
#endif

int main()
{
    keyboard();
    mouse();
#ifdef _WIN32
    directInput();
#endif
    std::puts("Input transitions, focus, cursor, wheel, button timing and axis stamps passed.");
}
