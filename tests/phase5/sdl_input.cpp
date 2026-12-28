#define SDL_MAIN_HANDLED
#include <SDL.h>
#include "Port/InputProvider.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <limits>
#include <thread>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (false)

using namespace dao::port::input;

static void push(SDL_Event event) { CHECK(SDL_PushEvent(&event) == 1); }

static void focus(Uint32 id, bool active)
{
    SDL_Event event{};
    event.type = SDL_WINDOWEVENT;
    event.window.event = active ? SDL_WINDOWEVENT_FOCUS_GAINED : SDL_WINDOWEVENT_FOCUS_LOST;
    event.window.windowID = id;
    push(event);
}

static void key(Uint32 id, SDL_Scancode code, bool down, bool repeat = false)
{
    SDL_Event event{};
    event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    event.key.keysym.scancode = code;
    event.key.windowID = id;
    event.key.repeat = repeat;
    push(event);
}

static void click(Uint32 id, Uint8 index, bool down)
{
    SDL_Event event{};
    event.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    event.button.windowID = id;
    event.button.button = index;
    push(event);
}

static void scroll(Uint32 id, float movement, bool flip = false)
{
    SDL_Event event{};
    event.type = SDL_MOUSEWHEEL;
    event.wheel.windowID = id;
    event.wheel.preciseY = movement;
    event.wheel.direction = flip ? SDL_MOUSEWHEEL_FLIPPED : SDL_MOUSEWHEEL_NORMAL;
    push(event);
}

static void synthetic(SDL_Window *window)
{
    constexpr auto keyboard = Device::Keyboard;
    constexpr auto mouse = Device::Mouse;
    const Uint32 id = SDL_GetWindowID(window);
    CHECK(!open(nullptr));
    auto capture = open(window);
    CHECK(capture);
    Changes changes;
    Keys keys{};
    Buttons buttons{};
    focus(id, false);
    key(id, SDL_SCANCODE_A, true);
    CHECK(!capture->acquire(keyboard));
    CHECK(capture->read(mouse, changes) == Result::Lost);
    focus(id, true);
    CHECK(capture->acquire(keyboard) && capture->acquire(mouse));
    CHECK(capture->snapshot(keys) == Result::Ready && !keys[0x1e]);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);

    key(id + 1, SDL_SCANCODE_ESCAPE, true);
    key(id, SDL_SCANCODE_UNKNOWN, true);
    key(id, SDL_SCANCODE_RCTRL, true);
    key(id, SDL_SCANCODE_W, true);
    key(id, SDL_SCANCODE_W, true, true);
    CHECK(capture->snapshot(keys) == Result::Ready && keys[0x9d] && keys[0x11]);
    State state;
    bool skip = false;
    std::vector<Command> commands;
    const auto emit = [&](Command command) { commands.push_back(command); };
    state.keyboard(*capture, skip, emit);
    CHECK(commands.size() == 1 && commands[0].code == 0x11 && commands[0].mask == control);
    CHECK(commands[0].action == Action::Down);
    CHECK(SDL_HasEvent(SDL_KEYDOWN)); // The viewer can still process this event.
    commands.clear();
    key(id, SDL_SCANCODE_RCTRL, false);
    state.keyboard(*capture, skip, emit);
    CHECK(commands.size() == 2 && commands[0].action == Action::Up && commands[0].mask == control);
    CHECK(commands[1].action == Action::Down && !commands[1].mask);

    click(id, SDL_BUTTON_RIGHT, true);
    click(id, SDL_BUTTON_MIDDLE, true);
    click(id + 1, SDL_BUTTON_LEFT, true);
    click(id, 0, true);
    click(id, 9, true);
    CHECK(capture->snapshot(buttons) == Result::Ready && buttons[1] && buttons[2] && !buttons[0]);
    CHECK(capture->read(mouse, changes) == Result::Ready && changes.size() == 2);
    CHECK(changes[0].index == 1 && changes[1].index == 2);
    click(id, SDL_BUTTON_RIGHT, false);
    click(id, SDL_BUTTON_MIDDLE, false);
    capture->discard(mouse);
    CHECK(capture->snapshot(buttons) == Result::Ready && !buttons[1] && !buttons[2]);
    SDL_Event move{};
    move.type = SDL_MOUSEMOTION;
    move.motion.windowID = id;
    move.motion.xrel = -9;
    move.motion.yrel = 17;
    push(move);
    scroll(id, 0.25f);
    scroll(id, 0.75f);
    scroll(id, 2.0f, true);
    scroll(id, std::numeric_limits<float>::infinity());
    commands.clear();
    state.mouse(*capture, true, false, emit);
    CHECK(commands.size() == 5 && state.dx == -9 && state.dy == 17);
    CHECK(commands[0].code == scrollUp && commands[1].code == scrollDown && commands[2].code == scrollDown);
    CHECK(commands[3].stamp.sequence == commands[4].stamp.sequence);
    CHECK(commands[3].code == relativeX && commands[4].code == relativeY);

    focus(id, false);
    commands.clear();
    state.keyboard(*capture, skip, emit);
    CHECK(commands.size() == 1 && commands[0].action == Action::Up && commands[0].code == 0x11);
    CHECK(capture->snapshot(buttons) == Result::Lost);
    focus(id, true);
    CHECK(capture->acquire(keyboard) && capture->acquire(mouse));
    CHECK(capture->snapshot(keys) == Result::Ready && !keys[0x11]);
    std::thread producer([&] {
        for (unsigned n = 0; n != 1025; ++n)
            key(id, SDL_SCANCODE_F5, (n & 1) == 0);
    });
    producer.join();
    CHECK(capture->read(keyboard, changes) == Result::Lost && changes.empty());
    CHECK(capture->acquire(keyboard));
    CHECK(capture->snapshot(keys) == Result::Ready && !keys[0x3f]);
    key(id, SDL_SCANCODE_F9, true);
    key(id, SDL_SCANCODE_F9, false);
    CHECK(capture->read(keyboard, changes) == Result::Ready && changes.size() == 2);
    CHECK(changes[0].index == 0x43 && changes[0].value && !changes[1].value);
    for (int i = 0; i < SDL_NUM_SCANCODES; ++i)
        CHECK(sdl::scan(static_cast<SDL_Scancode>(i)) < keys.size());
    CHECK(sdl::scan(SDL_SCANCODE_PRINTSCREEN) == printScreen && sdl::scan(SDL_SCANCODE_KP_ENTER) == 0x9c);
    CHECK(sdl::scan(SDL_SCANCODE_LEFT) == 0xcb && sdl::scan(SDL_SCANCODE_PAUSE) == 0xc5);
    capture.reset();
    key(id, SDL_SCANCODE_F2, true);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    std::puts("SDL input, focus, event ownership and overflow passed");
}

// Optional local check with actual window-system events. It accepts no input
// outside this window and records only whether the requested actions occurred.
static bool live(SDL_Window *window)
{
    auto capture = open(window);
    CHECK(capture);
    State state;
    bool skip = false, down = false, up = false, right = false, scroll = false, move = false;
    const auto emit = [&](Command c) {
        if (c.device == Device::Keyboard && c.code == 0x11)
        {
            down |= c.action == Action::Down;
            up |= c.action == Action::Up && c.stamp.sequence != 0;
        }
        if (c.device == Device::Mouse)
        {
            right |= c.code == firstButton + 1 && c.action == Action::Down;
            scroll |= c.code == scrollUp && c.action == Action::Scroll;
            move |= c.action == Action::Motion;
        }
    };
    const Uint32 start = SDL_GetTicks();
    while (SDL_GetTicks() - start < 45000)
    {
        SDL_Event event{};
        while (SDL_PollEvent(&event))
            if (event.type == SDL_QUIT)
                return false;
        state.keyboard(*capture, skip, emit);
        state.mouse(*capture, true, false, emit);
        if (down && up && right && scroll && move)
            break;
        SDL_Delay(5);
    }
    std::printf("SDL live events on %s, W press/release %d/%d, right click %d, wheel up %d, motion %d\n",
                SDL_GetCurrentVideoDriver(), down, up, right, scroll, move);
    return down && up && right && scroll && move;
}

int main(int argc, char **argv)
{
    SDL_SetMainReady();
    CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) == 0);
    const bool interactive = argc == 2 && std::strcmp(argv[1], "--live") == 0;
    SDL_Window *window = SDL_CreateWindow("DAO input check", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          480, 280, interactive ? SDL_WINDOW_SHOWN : SDL_WINDOW_HIDDEN);
    CHECK(window);
    if (interactive)
        CHECK(live(window));
    else
        synthetic(window);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
