// SPDX-License-Identifier: GPL-3.0-or-later
// Speed fixes for the original game. Each limits how often the main thread
// repeats work that does not need doing every frame:
//   - dropping closed resource sources: 10 times a second
//   - finding what is under a still mouse pointer: 20 times a second
//   - updating the sound system: 100 times a second
//   - locking the cursor to the full screen window: 10 times a second
//
// Files read beside the plugin:
//   off.flag     while it exists, the limits and the shortcut are bypassed
//   lookup.flag  present at start: remember where game objects are, instead of
//                searching for them again. Experimental, so off by default.
//   check.flag   while it exists, compare every remembered object with the
//                game's own search, and write the counts to speed.log
#include "dao/Hook.h"
#include "dao/Module.h"
#include "dao/Plugin.h"

#include <Windows.h>
#include <intrin.h>

#include <chrono>
#include <cstdio>
#include <filesystem>

#pragma intrinsic(_ReturnAddress)

namespace
{
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

wchar_t g_flag[MAX_PATH];
wchar_t g_checkFlag[MAX_PATH];
wchar_t g_log[MAX_PATH];
volatile bool g_off;

struct Count
{
    volatile LONG run, skipped;
};
Count g_sweep, g_mouse, g_sound, g_clip;

// Only the calls made once a frame are limited: other callers keep their own.
std::uintptr_t g_update, g_updateSound, g_pump;
DWORD g_mainThread;
bool calledFrom(void *address, std::uintptr_t function, std::size_t size)
{
    const auto a = reinterpret_cast<std::uintptr_t>(address);
    return a > function && a < function + size;
}

using SweepFn = bool(__fastcall *)(void *, int, int);
dao::Detour<SweepFn> g_sweepHook;
bool __fastcall Sweep(void *self, int edx, int incremental)
{
    static Clock::time_point last;
    const bool frame = calledFrom(_ReturnAddress(), g_update, 0x2000);
    if (frame)
        g_mainThread = GetCurrentThreadId();
    if (!g_off && (incremental & 0xff) && frame)
    {
        const auto now = Clock::now();
        if (now - last < milliseconds(100))
        {
            InterlockedIncrement(&g_sweep.skipped);
            return true;
        }
        last = now;
    }
    InterlockedIncrement(&g_sweep.run);
    return g_sweepHook.Original()(self, edx, incremental);
}

using MouseFn = void(__fastcall *)(void *, int);
dao::Detour<MouseFn> g_mouseHook;
void __fastcall MouseMoves(void *self, int edx)
{
    static POINT last;
    static Clock::time_point lastTest;
    POINT at{};
    GetCursorPos(&at);
    const bool held = (GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) |
                       GetAsyncKeyState(VK_MBUTTON)) & 0x8000;
    const auto now = Clock::now();
    if (!g_off && !held && at.x == last.x && at.y == last.y && now - lastTest < milliseconds(50))
    {
        InterlockedIncrement(&g_mouse.skipped);
        return;
    }
    last = at;
    lastTest = now;
    InterlockedIncrement(&g_mouse.run);
    g_mouseHook.Original()(self, edx);
}

using SoundFn = void(__fastcall *)(void *, int, int, float);
dao::Detour<SoundFn> g_soundHook;
void __fastcall Sound(void *self, int edx, int mode, float dt)
{
    // Skipped frames' time is carried into the next update.
    static float pending;
    static int lastMode = -1;
    static Clock::time_point last;
    if (calledFrom(_ReturnAddress(), g_updateSound, 0x100))
    {
        pending += dt;
        const auto now = Clock::now();
        if (!g_off && mode == lastMode && now - last < milliseconds(10))
        {
            InterlockedIncrement(&g_sound.skipped);
            return;
        }
        last = now;
        lastMode = mode;
        dt = pending;
        pending = 0;
    }
    InterlockedIncrement(&g_sound.run);
    g_soundHook.Original()(self, edx, mode, dt);
}

using ClipFn = void(__fastcall *)(void *, int);
dao::Detour<ClipFn> g_clipHook;
void __fastcall Clip(void *self, int edx)
{
    // Only the once-a-frame call is limited: window events still apply at once.
    static Clock::time_point last;
    if (calledFrom(_ReturnAddress(), g_pump, 0xB0))
    {
        const auto now = Clock::now();
        if (!g_off && now - last < milliseconds(100))
        {
            InterlockedIncrement(&g_clip.skipped);
            return;
        }
        last = now;
    }
    InterlockedIncrement(&g_clip.run);
    g_clipHook.Original()(self, edx);
}

// A game object is reached through a small wrapper the world database owns:
// vtable, id, reference count, object. Every way of removing one ends in the
// wrapper's destructor, so that is where it is forgotten.
struct Proxy
{
    void *vtable;
    unsigned int id, references;
    void *object;
};
constexpr unsigned int kSlots = 4096;
Proxy *volatile g_known[kSlots];
volatile LONG g_removals;
volatile bool g_check;
volatile LONG g_hits, g_misses, g_wrong, g_destroyed;
void *g_proxyVtable;
void **g_database;

using DestroyFn = void *(__fastcall *)(Proxy *, int, unsigned int);
DestroyFn g_destroy;
void *__fastcall Destroy(Proxy *self, int edx, unsigned int flags)
{
    InterlockedIncrement(&g_removals);
    InterlockedIncrement(&g_destroyed);
    InterlockedCompareExchangePointer(reinterpret_cast<void *volatile *>(&g_known[self->id % kSlots]), nullptr, self);
    return g_destroy(self, edx, flags);
}

using FindFn = Proxy *(__fastcall *)(void *, int, unsigned int, int);
using ReleaseFn = void(__fastcall *)(void *, int, Proxy **);
FindFn g_find;
ReleaseFn g_release;
using GetFn = bool(__fastcall *)(void *, int, unsigned int, void **);
dao::Detour<GetFn> g_getHook;
bool __fastcall GetObject(void *self, int edx, unsigned int id, void **out)
{
    // Only the main thread uses the memory; other threads search as before.
    if (g_off || id == 0xffffffff || GetCurrentThreadId() != g_mainThread)
        return g_getHook.Original()(self, edx, id, out);
    Proxy *const known = g_known[id % kSlots];
    if (known && known->vtable == g_proxyVtable && known->id == id && known->references != 0 &&
        known->references != 0xffffffff && known->object)
    {
        ++g_hits;
        void *const answer = known->object;
        if (g_check)
        {
            const bool missing = g_getHook.Original()(self, edx, id, out);
            if (missing || *out != answer)
                InterlockedIncrement(&g_wrong);
            return missing;
        }
        *out = answer;
        return false; // found
    }
    ++g_misses;
    const LONG before = g_removals;
    const bool missing = g_getHook.Original()(self, edx, id, out);
    if (!missing && *g_database)
    {
        Proxy *proxy = g_find(*g_database, 0, id, 1);
        if (proxy)
        {
            if (proxy->vtable == g_proxyVtable && proxy->id == id && before == g_removals)
                g_known[id % kSlots] = proxy;
            g_release(*g_database, 0, &proxy);
        }
    }
    return missing;
}

bool placeObjectCache()
{
    g_find = reinterpret_cast<FindFn>(dao::Module::Address(dao::AddressId{5040}));
    g_release = reinterpret_cast<ReleaseFn>(dao::Module::Address(dao::AddressId{5054}));
    g_database = reinterpret_cast<void **>(dao::Module::Address(dao::AddressId{100181}));
    void **table = reinterpret_cast<void **>(dao::Module::Address(dao::AddressId{63146}));
    // Slot 5 is the wrapper's destructor. Refuse anything unexpected.
    if (reinterpret_cast<std::uintptr_t>(table[5]) != dao::Module::Address(dao::AddressId{5617}))
        return false;
    g_proxyVtable = table;
    DWORD protection;
    if (!VirtualProtect(&table[5], sizeof(void *), PAGE_READWRITE, &protection))
        return false;
    // The game is not running yet, so nothing is looked up between these two.
    if (!g_getHook.Attach(dao::AddressId{33354}, &GetObject))
    {
        VirtualProtect(&table[5], sizeof(void *), protection, &protection);
        return false;
    }
    g_destroy = reinterpret_cast<DestroyFn>(table[5]);
    table[5] = reinterpret_cast<void *>(&Destroy);
    VirtualProtect(&table[5], sizeof(void *), protection, &protection);
    return true;
}

DWORD WINAPI Watch(void *)
{
    for (unsigned tick = 0;; ++tick)
    {
        Sleep(100);
        g_off = GetFileAttributesW(g_flag) != INVALID_FILE_ATTRIBUTES;
        g_check = GetFileAttributesW(g_checkFlag) != INVALID_FILE_ATTRIBUTES;
        if (tick % 50 != 49 || !g_check)
            continue;
        FILE *log = nullptr;
        if (_wfopen_s(&log, g_log, L"w") == 0)
        {
            std::fprintf(log, "limits skipped: sweep %ld, mouse %ld, sound %ld, cursor %ld\n", g_sweep.skipped,
                         g_mouse.skipped, g_sound.skipped, g_clip.skipped);
            std::fprintf(log, "objects: remembered %ld, searched %ld, destroyed %ld, WRONG %ld\n", g_hits, g_misses,
                         g_destroyed, g_wrong);
            std::fclose(log);
        }
    }
}
} // namespace

extern "C" __declspec(dllexport) bool DAOLib_Load(const dao::LoaderInfo *info)
{
    if (info->apiVersion != dao::kPluginApiVersion || !info->knownExecutable)
        return false;
    const auto folder = std::filesystem::path(info->pluginPath).parent_path();
    wcsncpy_s(g_flag, (folder / L"off.flag").c_str(), _TRUNCATE);
    wcsncpy_s(g_checkFlag, (folder / L"check.flag").c_str(), _TRUNCATE);
    wcsncpy_s(g_log, (folder / L"speed.log").c_str(), _TRUNCATE);
    g_update = dao::Module::Address(dao::AddressId{378});         // EclipseGame::Update
    g_updateSound = dao::Module::Address(dao::AddressId{10500}); // CClientExoApp::UpdateSound
    g_pump = dao::Module::Address(dao::AddressId{442});          // PlatformWin32::PumpMessages
    const bool placed = g_clipHook.Attach(dao::AddressId{412}, &Clip) &&
                        g_sweepHook.Attach(dao::AddressId{4652}, &Sweep) &&
                        g_mouseHook.Attach(dao::AddressId{6689}, &MouseMoves) &&
                        g_soundHook.Attach(dao::AddressId{9940}, &Sound);
    if (!placed)
        return false;
    // A shortcut that cannot be placed leaves the limits working without it.
    if (GetFileAttributesW((folder / L"lookup.flag").c_str()) != INVALID_FILE_ATTRIBUTES)
        placeObjectCache();
    CloseHandle(CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr));
    return true;
}
