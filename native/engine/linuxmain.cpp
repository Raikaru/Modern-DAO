#ifdef _WIN32
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <filesystem>
#else
#include <SDL.h>
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#include "PCH/AppPCH.h"
#include "Port/ApplicationProvider.h"
#include "Port/WindowProvider.h"
#include "Port/LocationProvider.h"
#include "Port/FileProvider.h"
#include "ECInput/RawInput.h"
#include "Input/DeviceStates.h"
#include "Eclipse/IPlatform.h"
#include "Eclipse/IGraphicsInternal.h"
#include "Graphics/GraphicsDriver.h"
#include "Graphics/ISceneInstance.h"
#include "EclipseGame.h"
#include "Multithreading/ThreadManager.h"
#include "Physics/PhysicsManager.h"
#include "Rect.h"
#include "CClientOptions.h"
#include "Port/CampaignLookups.h"

#ifdef DAO_CAMPAIGN_SCENARIOS
namespace dao::bench { void updateScenario(); }
#endif
#ifdef DAO_CAMPAIGN_CPU_TESTS
namespace dao::bench { int materialRangeCheck(); int campaignLookupCheck(); }
#endif
#ifdef DAO_PHYSICS_BINDING_TEST
namespace dao::bench { int physicsBindingCheck(); }
#endif

extern CClientOptions *g_ClientOptions;
extern Eclipse::IGraphicsInternal *g_graphics;
float DAT_00c1d3d8 = std::numeric_limits<float>::infinity();
double DAT_00c1d3d0 = std::numeric_limits<double>::infinity();

namespace dao::port
{
#ifdef _WIN32
class InstanceLock final : public NamedMutex
{
    HANDLE handle;

  public:
    explicit InstanceLock(HANDLE mutex) : handle(mutex)
    {
    }
    ~InstanceLock() override
    {
        CloseHandle(handle);
    }
    bool tryLock() override
    {
        const auto result = WaitForSingleObject(handle, 0);
        return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    void unlock() override
    {
        ReleaseMutex(handle);
    }
};
ProcessLock openMutex(const wchar_t *name)
{
    if (!name)
        return {};
    const auto handle = CreateMutexW(nullptr, FALSE, name);
    if (!handle)
        return {};
    return std::make_unique<InstanceLock>(handle);
}
#else
class InstanceLock final : public NamedMutex
{
    int fd;

  public:
    explicit InstanceLock(int file) : fd(file)
    {
    }
    ~InstanceLock() override
    {
        close(fd);
    }
    bool tryLock() override
    {
        return flock(fd, LOCK_EX | LOCK_NB) == 0;
    }
    void unlock() override
    {
        flock(fd, LOCK_UN);
    }
};
ProcessLock openMutex(const wchar_t *name)
{
    if (!name)
        return {};
    const char *home = std::getenv("HOME");
    if (!home || !*home)
        return {};
    const auto dir = std::filesystem::path(home) / ".local/share/modern-dao";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
        return {};
    std::string file;
    for (auto c : paths::utf8(name))
        file += (std::isalnum((unsigned char)c) ? c : '_');
    const auto fd = open((dir / (file + ".lock")).c_str(), O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_RDWR, 0600);
    if (fd < 0)
        return {};
    return std::make_unique<InstanceLock>(fd);
}

#endif

struct LinuxApp final : Application
{
    bool launch(const wchar_t *, const wchar_t *) override
    {
        return false;
    }
    bool openWebPage(const wchar_t *) override
    {
        return false;
    }
    void requestQuit() override
    {
        SDL_Event event{};
        event.type = SDL_QUIT;
        SDL_PushEvent(&event);
    }
    void warning(const wchar_t *message, const wchar_t *title) override
    {
        fprintf(stderr, "%s: %s\n", paths::utf8(title ? title : L"DAO").c_str(),
                paths::utf8(message ? message : L"").c_str());
    }
};
Application &application()
{
    static LinuxApp app;
    return app;
}

namespace window
{
static SDL_Window *window(Surface p)
{
    return static_cast<SDL_Window *>(p);
}

// The renderer stretches the game's image over the whole window, which is the
// desktop in full screen. The game works in its own resolution, so mouse
// positions have to be converted between the two.
void gameSize(int &w, int &h)
{
    w = g_ClientOptions->resolutionWidth.Get();
    h = g_ClientOptions->resolutionHeight.Get();
    if (w < 320 || w > 8192)
        w = 1280;
    if (h < 200 || h > 8192)
        h = 800;
}
Point toGame(SDL_Window *w, int x, int y)
{
    int ww = 0, wh = 0, gw, gh;
    SDL_GetWindowSize(w, &ww, &wh);
    gameSize(gw, gh);
    if (ww <= 0 || wh <= 0)
        return {x, y};
    return {x * gw / ww, y * gh / wh};
}

class Host final : public Display
{
    bool captured = false;
    Bounds clipBounds{};

  public:
    Quit pump(Surface filter) override
    {
        SDL_Event e{};
        while (SDL_PollEvent(&e))
        {
            if (e.type == SDL_QUIT)
                return {true, 0};
            if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_CLOSE)
                return {true, 0};
            if (filter)
                continue;
            auto *devices = Input::DeviceStates::Get();
            auto *raw = devices ? devices->GetRawInputDevice() : nullptr;
            if (!raw)
                continue;
            if (e.type == SDL_WINDOWEVENT)
            {
                if (e.window.event == SDL_WINDOWEVENT_ENTER)
                    raw->SetCursorInside(true);
                if (e.window.event == SDL_WINDOWEVENT_LEAVE)
                    raw->SetCursorInside(false);
                if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                    raw->SkipKeyboardBatch();
            }
            if (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP)
            {
                raw->SetCursorInside(true);
                auto *from = SDL_GetWindowFromID(e.type == SDL_MOUSEMOTION ? e.motion.windowID : e.button.windowID);
                const int x = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x;
                const int y = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
                const Point position = from ? toGame(from, x, y) : Point{x, y};
                raw->SetHeldCursorPoint(SDL_GetRelativeMouseMode() ? Point{-1, -1} : position);
            }
            if (e.type == SDL_TEXTINPUT)
                for (auto ch : paths::wide(e.text.text))
                    raw->AddTypedCharacter({ch});
            if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP)
            {
                int key = e.key.keysym.sym;
                unsigned code = key < 128 ? unsigned(std::toupper(key)) : 0;
                if (key >= SDLK_F1 && key <= SDLK_F12)
                    code = 0x70 + key - SDLK_F1;
                switch (key)
                {
                case SDLK_LEFT:
                    code = 0x25;
                    break;
                case SDLK_UP:
                    code = 0x26;
                    break;
                case SDLK_RIGHT:
                    code = 0x27;
                    break;
                case SDLK_DOWN:
                    code = 0x28;
                    break;
                case SDLK_HOME:
                    code = 0x24;
                    break;
                case SDLK_END:
                    code = 0x23;
                    break;
                case SDLK_DELETE:
                    code = 0x2e;
                    break;
                case SDLK_INSERT:
                    code = 0x2d;
                    break;
                case SDLK_PAGEDOWN:
                    code = 0x22;
                    break;
                case SDLK_PAGEUP:
                    code = 0x21;
                    break;
                default:
                    break;
                }
                if (code)
                    raw->QueueEvent({code, e.type == SDL_KEYDOWN ? 0x20000u : 0x10000u, raw->GetModifierMask(),
                                     static_cast<unsigned char>(key > 0 && key < 127 ? key : 0)});
            }
        }
        return {false, 0};
    }
    bool bounds(Surface s, Area area, Bounds &out) override
    {
        if (area == Area::Desktop)
        {
            SDL_Rect r{};
            if (SDL_GetDisplayBounds(0, &r))
                return false;
            out = {r.x, r.y, r.x + r.w, r.y + r.h};
            return true;
        }
        if (!s)
            return false;
        int x = 0, y = 0, w, h;
        SDL_GetWindowSize(window(s), &w, &h);
        if (area == Area::Client)
            gameSize(w, h);
        if (area == Area::Outer)
            SDL_GetWindowPosition(window(s), &x, &y);
        out = {x, y, x + w, y + h};
        return true;
    }
    std::uint32_t style(Surface s) override
    {
        return s ? SDL_GetWindowFlags(window(s)) : 0;
    }
    void restoreStyle(Surface s, bool windowed, std::uint32_t flags) override
    {
        if (!s)
            return;
        SDL_SetWindowFullscreen(window(s), windowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
        SDL_SetWindowBordered(window(s), flags & SDL_WINDOW_BORDERLESS ? SDL_FALSE : SDL_TRUE);
    }
    Mode desktopMode() override
    {
        SDL_DisplayMode mode{};
        SDL_GetDesktopDisplayMode(0, &mode);
        return {unsigned(mode.w), unsigned(mode.h), false};
    }
    Bounds frame(int w, int h, std::uint32_t, bool) override
    {
        return {0, 0, w, h};
    }
    bool resize(Surface s, int w, int h) override
    {
        if (!s || w <= 0 || h <= 0)
            return false;
        SDL_SetWindowSize(window(s), w, h);
        return true;
    }
    void move(Surface s, Point p) override
    {
        if (s)
            SDL_SetWindowPosition(window(s), p.x, p.y);
    }
    void visible(Surface s, bool show) override
    {
        if (s)
            (show ? SDL_ShowWindow : SDL_HideWindow)(window(s));
    }
    void showNormal(Surface s) override
    {
        if (s)
        {
            SDL_RestoreWindow(window(s));
            SDL_ShowWindow(window(s));
        }
    }
    void activate(Surface s) override
    {
        if (s)
            SDL_RaiseWindow(window(s));
    }
    void title(Surface s, const wchar_t *text) override
    {
        if (s && text)
            SDL_SetWindowTitle(window(s), paths::utf8(text).c_str());
    }
    bool pointer(Surface s, Point &p) override
    {
        if (!s)
            return false;
        int x = 0, y = 0;
        SDL_GetMouseState(&x, &y);
        p = toGame(window(s), x, y);
        return true;
    }
    bool warp(Surface s, Point p) override
    {
        if (!s)
            return false;
        int ww = 0, wh = 0, gw, gh;
        SDL_GetWindowSize(window(s), &ww, &wh);
        gameSize(gw, gh);
        SDL_WarpMouseInWindow(window(s), p.x * ww / gw, p.y * wh / gh);
        return true;
    }
    bool clip(const Bounds *region) override
    {
        auto *s = SDL_GetMouseFocus();
        if (!s)
            return false;
        captured = region;
        if (region)
            clipBounds = *region;
        SDL_SetWindowGrab(s, region ? SDL_TRUE : SDL_FALSE);
        return true;
    }
    bool clipping(Bounds &r) override
    {
        if (captured)
            r = clipBounds;
        return captured;
    }
    void cursorVisible(bool show) override
    {
        SDL_ShowCursor(show ? SDL_ENABLE : SDL_DISABLE);
    }
};
Display &display()
{
    static Host host;
    return host;
}
} // namespace window
} // namespace dao::port

namespace
{
using namespace dao::port::window;
class LinuxPlatform final : public Eclipse::IPlatform
{
    SDL_Window *handle = nullptr;
    int pendingW = 0, pendingH = 0;
    bool windowed = true;

  public:
    ~LinuxPlatform() override
    {
        DestroyMainWindow();
    }
    bool CreateMainWindow() override
    {
        if (handle)
            return true;
        int w, h;
        gameSize(w, h);
        fprintf(stderr, "Creating SDL Vulkan window %dx%d\n", w, h);
        handle = SDL_CreateWindow("Dragon Age: Origins", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                                  SDL_WINDOW_VULKAN | SDL_WINDOW_SHOWN);
        if (!handle)
            fprintf(stderr, "SDL %s\n", SDL_GetError());
        SDL_StartTextInput();
        return handle;
    }
    bool DestroyMainWindow() override
    {
        if (handle)
        {
            SDL_StopTextInput();
            SDL_DestroyWindow(handle);
            handle = nullptr;
        }
        return true;
    }
    Surface GetMainWindow() override
    {
        return handle;
    }
    bool IsWindowActive() override
    {
        return !handle || (SDL_GetWindowFlags(handle) & SDL_WINDOW_INPUT_FOCUS);
    }
    void SetForegroundWindow() override
    {
        display().activate(handle);
    }
    void ShowMainWindow() override
    {
        display().showNormal(handle);
    }
    void ClipCursorToWindow() override
    {
        if (handle)
            SDL_SetWindowGrab(handle, SDL_TRUE);
    }
    void UnclipCursor() override
    {
        if (handle)
            SDL_SetWindowGrab(handle, SDL_FALSE);
    }
    void HoldCursor() override
    {
        SDL_SetRelativeMouseMode(SDL_TRUE);
        if (auto *raw = Input::DeviceStates::Get()->GetRawInputDevice())
            raw->SetHeldCursorPoint({-1, -1});
    }
    void ReleaseCursor() override
    {
        SDL_SetRelativeMouseMode(SDL_FALSE);
        Point p{};
        if (auto *raw = Input::DeviceStates::Get()->GetRawInputDevice(); raw && display().pointer(handle, p))
            raw->SetHeldCursorPoint(p);
    }
    void SetCursorClientPosition(Point p) override
    {
        if (display().warp(handle, p))
            if (auto *raw = Input::DeviceStates::Get()->GetRawInputDevice())
                raw->SetHeldCursorPoint(p);
    }
    bool GetCursorEdge(int *out) override
    {
        Point p{};
        if (!out || !display().pointer(handle, p))
            return false;
        Rect client = GetClientRect();
        out[0] = edge(p.x, client.w);
        out[1] = edge(p.y, client.h);
        return true;
    }
    bool PumpMessages(int *exitCode) override
    {
#ifdef DAO_CAMPAIGN_SCENARIOS
        dao::bench::updateScenario();
#endif
        if (auto *raw = Input::DeviceStates::Get()->GetRawInputDevice())
            raw->ClearTypedInput();
        const auto quit = display().pump();
        if (!quit.requested)
            return false;
        if (exitCode)
            *exitCode = quit.code;
        return true;
    }
    bool SetPendingDisplayMode(int w, int h, bool mode) override
    {
        pendingW = w;
        pendingH = h;
        windowed = mode;
        return true;
    }
    void ApplyPendingDisplayMode() override
    {
        if (!handle || !pendingW || !pendingH)
            return;
        display().restoreStyle(handle, windowed, 0);
        if (windowed)
            display().resize(handle, pendingW, pendingH);
        // As in the original: rebuild the game's screen at the new size, or it
        // keeps drawing the old one while the mouse follows the new one.
        g_graphics->GetCurrentScene()->umbraScene->renderingSuspended = true;
        while (Graphics::GetCurrentDriver()->IsInScene())
            SDL_Delay(10);
        fprintf(stderr, "Changing display mode to %dx%d %s\n", pendingW, pendingH, windowed ? "windowed" : "full screen");
        if (!g_graphics->ChangeDisplayMode(handle, pendingH, pendingW, !windowed))
        {
            fprintf(stderr, "Display mode change failed\n");
            g_graphics->ChangeDisplayMode(handle, -1, -1, false);
        }
        g_graphics->GetCurrentScene()->umbraScene->renderingSuspended = false;
        pendingW = pendingH = 0;
    }
    Rect GetClientRect() override
    {
        Bounds b{};
        display().bounds(handle, Area::Client, b);
        return {b.left, b.top, b.width(), b.height()};
    }
    bool IsSSESupported() override
    {
        return true;
    }
    bool InitializePhysics() override
    {
        return Physics::PhysicsManager::Get()->Initialize(1, 1);
    }
    ECBase::ECString GetExecutableVersion() override
    {
        return ECBase::ECString(L"1.05.13263.0");
    }
};
} // namespace

int main(int argc, char **argv)
try
{
    std::setlocale(LC_CTYPE, "");
#ifdef _WIN32
    // Start like the original: from the game's own folder, however launched.
    const auto home = dao::port::paths::parentDirectory(dao::port::paths::executable());
    if (!home.empty())
        dao::port::files::setWorkingDirectory(home.c_str());
    // A windowed program has no console, so keep the messages in a file.
    const auto errorHandle = GetStdHandle(STD_ERROR_HANDLE);
    if (errorHandle == nullptr || errorHandle == INVALID_HANDLE_VALUE)
    {
        const auto documents = dao::port::paths::documents();
        if (!documents.empty())
        {
            const auto logs = std::filesystem::path(documents) / L"BioWare" / L"Dragon Age" / L"Logs";
            std::error_code ignored;
            std::filesystem::create_directories(logs, ignored);
            if (_wfreopen((logs / L"ModernDAO.log").c_str(), L"w", stderr))
                _wfreopen((logs / L"ModernDAO.out.log").c_str(), L"w", stdout);
        }
    }
#endif
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    if (std::getenv("DAO_OBJECT_LOOKUP") && std::getenv("DAO_ARCHIVE_SWEEP"))
    {
        const auto &options = dao::port::campaignLookups();
        std::fprintf(stderr, "bench: object_lookup=%d archive_sweep=%d material_plan=%d\n",
                     int(options.objects), int(options.archives), int(options.materials));
    }
#ifdef DAO_CAMPAIGN_CPU_TESTS
    if (argc == 2 && std::strcmp(argv[1], "--material-range-check") == 0)
        return dao::bench::materialRangeCheck();
    if (argc == 2 && std::strcmp(argv[1], "--campaign-lookup-check") == 0)
        return dao::bench::campaignLookupCheck();
#endif
#ifdef DAO_PHYSICS_BINDING_TEST
    if (argc == 2 && std::strcmp(argv[1], "--physics-binding-check") == 0)
        return dao::bench::physicsBindingCheck();
#endif
    fprintf(stderr, "Modern DAO Linux engine starting\n");
#ifndef DAO_ENGINE_VULKAN
#ifdef _WIN32
    SDL_SetMainReady();
#else
    setenv("DXVK_WSI_DRIVER", "SDL2", 1);
#endif
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER) < 0)
    {
        fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }
    auto lock = dao::port::openMutex(L"dragonage");
    if (!lock || !lock->tryLock())
        return 2;
    int code = 1;
    {
        LinuxPlatform platform;
        if (!Multithreading::ThreadManager::Create())
            return 3;
        if (auto *game = EclipseGame::Create(&platform))
        {
            fprintf(stderr, "Starting EclipseGame::Run\n");
#ifdef _WIN32
            // Saves, settings and mods come from Documents, as in the original.
            // A UserData folder beside the program keeps them separate instead.
            std::string args;
            std::error_code ignored;
            if (std::filesystem::is_directory(L"UserData", ignored))
                args = "-writedir=.\\UserData";
#else
            std::string args = "-writedir=.\\UserData";
#endif
            for (int i = 1; i < argc; i++)
            {
                args += ' ';
                args += argv[i];
            }
            code = game->Run(ECBase::ECString(args.c_str()));
            fprintf(stderr, "EclipseGame::Run returned %d\n", code);
            EclipseGame::Destroy();
        }
        Multithreading::ThreadManager::Destroy();
    }
    lock->unlock();
    SDL_Quit();
    return code;
}
catch (const std::exception &e)
{
    fprintf(stderr, "Startup: %s\n", e.what());
    return 4;
}
