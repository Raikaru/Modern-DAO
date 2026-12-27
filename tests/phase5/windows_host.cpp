#define NOMINMAX
#include "Port/ApplicationProvider.h"
#include "Port/AdapterProvider.h"
#include "D3DDriver/NativeRect.h"
#include "Port/FileProvider.h"
#include "Port/SettingsProvider.h"
#include "Port/Threads.h"
#include "Port/UpdateProvider.h"
#include "Port/WindowProvider.h"
#include "Port/Time.h"
#include "Port/LocationProvider.h"
#include <thread>
#include "Port/Sync.h"
#include "Port/Providers/WindowsPath.h"

#include <cstddef>
#include <cstdio>
#include <cwchar>
#include <string>

#define EXPECT(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return false; } } while (false)

#include "file_stream.h"

namespace host = dao::port;

struct Temporary
{
    wchar_t path[MAX_PATH]{};
    ~Temporary() { if (*path) ::DeleteFileW(path); }
    bool create()
    {
        wchar_t folder[MAX_PATH]{};
        const auto count = ::GetTempPathW(MAX_PATH, folder);
        return count > 0 && count < MAX_PATH && ::GetTempFileNameW(folder, L"dao", 0, path) != 0;
    }
};

static bool displayTests()
{
    using namespace dao::port::window;
    struct TemporaryWindow
    {
        HWND handle;
        ~TemporaryWindow() { if (handle) ::DestroyWindow(handle); }
    } window{::CreateWindowExW(0, L"STATIC", L"DAO host test", WS_POPUP, 0, 0, 96, 64,
                               nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr)};
    EXPECT(window.handle);
    auto &host = display();
    Bounds client{}, outer{};
    EXPECT(host.bounds(window.handle, Area::Client, client));
    EXPECT(host.bounds(window.handle, Area::Outer, outer));
    EXPECT(client.width() > 0 && client.width() == outer.width());
    EXPECT(client.height() > 0 && client.height() == outer.height());
    const auto frame = host.frame(160, 100, WS_POPUP, false);
    EXPECT(frame.width() == 160 && frame.height() == 100);
    EXPECT(!host.resize(nullptr, 10, 10) && !host.resize(window.handle, -1, 20));
    EXPECT(host.resize(window.handle, frame.width(), frame.height()));
    EXPECT(host.bounds(window.handle, Area::Client, client) && client.width() == 160 && client.height() == 100);
    const auto mode = host.desktopMode();
    EXPECT((mode.width && mode.height) || (!mode.width && !mode.height));
    const D3DDriver::NativeRect absent(nullptr);
    EXPECT(!absent.get());
    const Bounds clip{-20, 5, 47, 64};
    const D3DDriver::NativeRect copied(&clip);
    EXPECT(copied.get() && copied.get()->left == -20 && copied.get()->top == 5 &&
           copied.get()->right == 47 && copied.get()->bottom == 64);
    const auto bytes = ::dao::port::adapter::videoMemoryBytes();
    std::printf("Display %u x %u, adapter estimate %u MiB\n", mode.width, mode.height,
                ::dao::port::adapter::memoryMiB(bytes));
    host.title(window.handle, L"Port contract");
    wchar_t title[32]{};
    EXPECT(::GetWindowTextW(window.handle, title, 32) == 13);
    EXPECT(std::wcscmp(title, L"Port contract") == 0);
    EXPECT(!host.pump().requested);
    ::PostQuitMessage(37);
    const Quit splash = host.pump(window.handle);
    if (splash.requested)
        EXPECT(splash.code == 37);
    const Quit quit = host.pump();
    EXPECT(quit.requested && quit.code == 37);
    EXPECT(!host.pump().requested);
    return true;
}

static bool fileTests()
{
    using namespace dao::port::files;
    Temporary scratch;
    EXPECT(scratch.create());
    struct ScratchFile : Storage
    {
        ~ScratchFile() { closeFile(); }
    } file;
    EXPECT(!file.isOpen() && file.fileSize() == invalidPosition);
    file.openFile(scratch.path, {readAccess | writeAccess, openExisting, 0});
    EXPECT(file.isOpen());
    const unsigned char bytes[] = {1, 2, 0, 255};
    EXPECT(file.writeBytes(bytes, 4) == 4 && file.flushFile());
    EXPECT(file.fileSize() == 4 && file.seekFile(end, -1) == 3);
    unsigned char last{};
    EXPECT(file.readBytes(&last, 1) == 1 && last == 255);
    EXPECT(file.readBytes(&last, 1) == 0);
    EXPECT(file.seekFile(begin, 2) == 2 && file.truncateFile() == 1);
    EXPECT(file.fileSize() == 2);
    file.closeFile();
    file.closeFile();
    EXPECT(!file.isOpen());
    int hits = 0;
    EXPECT(find(scratch.path, [&](const Entry &entry) {
        if (entry.size == 2 && !entry.directory)
            ++hits;
    }));
    EXPECT(hits == 1);

    EXPECT(checkStreams(scratch.path));
    wchar_t before[MAX_PATH]{}, after[MAX_PATH]{};
    EXPECT(::GetCurrentDirectoryW(MAX_PATH, before) > 0);
    const auto path = host::moviePath(L"logos\\intro scene.bik");
    EXPECT(::GetCurrentDirectoryW(MAX_PATH, after) > 0);
    EXPECT(std::wcscmp(before, after) == 0);
    EXPECT(path.find("intro scene.bik") != std::string::npos);
    EXPECT(host::moviePath(nullptr).empty() && host::moviePath(L"").empty());
    return true;
}

static bool watchTests()
{
    using namespace dao::port::files;
    Temporary reserved;
    EXPECT(reserved.create());
    const std::wstring name(reserved.path);
    EXPECT(::DeleteFileW(reserved.path));
    reserved.path[0] = L'\0';
    const auto *folder = name.c_str();
    EXPECT(::CreateDirectoryW(folder, nullptr));
    struct EmptyDirectory
    {
        const wchar_t *path;
        ~EmptyDirectory() { ::RemoveDirectoryW(path); }
    } cleanup{folder};
    Temporary scratch;
    struct Watch : Storage { ~Watch() { closeFile(); } } watch;
    watch.openFile(folder, {watchAccess, openExisting, 0});
    EXPECT(watch.isOpen());
    unsigned size = 0;
    EXPECT(!watch.pollWatch(&size) && !watch.startWatch(0));
    EXPECT(watch.startWatch(4096) && !watch.startWatch(4096));
    EXPECT(::GetTempFileNameW(folder, L"dao", 0, scratch.path));
    EXPECT(::WaitForSingleObject(watch.events[watch.index], 5000) == WAIT_OBJECT_0);
    const auto *record = static_cast<const FILE_NOTIFY_INFORMATION *>(watch.pollWatch(&size));
    constexpr auto header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
    EXPECT(record && size >= header && record->FileNameLength <= size - header);
    const auto *leaf = std::wcsrchr(scratch.path, L'\\');
    EXPECT(leaf && record->Action == FILE_ACTION_ADDED && record->FileNameLength % sizeof(wchar_t) == 0);
    EXPECT(std::wstring(record->FileName, record->FileNameLength / sizeof(wchar_t)) == leaf + 1);
    EXPECT(!watch.startWatch(4096));
    watch.stopWatch();
    watch.stopWatch();
    EXPECT(!watch.pollWatch(&size));
    watch.closeFile();
    watch.openFile(folder, {watchAccess, openExisting, 0});
    EXPECT(watch.isOpen() && watch.startWatch(4096));
    watch.closeFile();
    EXPECT(!watch.isOpen());
    return true;
}

static bool profileTests()
{
    Temporary scratch;
    EXPECT(scratch.create());
    auto &store = host::settings();
    wchar_t text[8]{};
    EXPECT(store.write(scratch.path, L"Port", L"Run", L"test"));
    EXPECT(store.read(scratch.path, L"Port", L"Run", text, 8) == 4);
    EXPECT(std::wcscmp(text, L"test") == 0);
    EXPECT(store.read(scratch.path, L"Port", L"Missing", text, 8) == 0);
    return true;
}

static int worker(void *context)
{
    auto *value = static_cast<host::threads::Id *>(context);
    *value = host::threads::current();
    return 0;
}

static bool threadTests()
{
    host::updater::Backend updater;
    EXPECT(updater.error() == 0); // Compile and destroy only. Never touch the installed service.
    auto event = host::sync::create(false, true);
    EXPECT(event && host::sync::wait(event, 0) && !host::sync::wait(event, 0));
    EXPECT(host::sync::signal(event) && host::sync::wait(event, 0));
    host::sync::close(event);
    host::threads::Id id{}, observed{};
    const auto thread = host::threads::start<worker>(&observed, true, id);
    EXPECT(thread && id && !host::threads::wait(thread, 0));
    EXPECT(host::threads::resume(thread));
    EXPECT(host::threads::wait(thread, 5000) && id == observed);
    host::threads::close(thread);
    const auto start = host::Time::microseconds();
    host::Time::delay(1);
    EXPECT(host::Time::microseconds() >= start);
    return true;
}

static bool processTests()
{
    const auto image = host::paths::executable();
    EXPECT(!image.empty() && !host::paths::parentDirectory(image).empty());
    EXPECT(host::paths::absolute(image.c_str()) == image);
    EXPECT(host::paths::absolute(nullptr).empty() && host::paths::absolute(L"").empty());
    EXPECT(!host::paths::absolute(L".").empty());
    EXPECT(!host::openMutex(nullptr) && !host::openMutex(L""));
    const auto name = L"DAOPhase5Test-" + std::to_wstring(::GetCurrentProcessId());
    auto first = host::openMutex(name.c_str());
    auto second = host::openMutex(name.c_str());
    EXPECT(first && second && first->tryLock());
    bool acquired = false;
    auto contender = [&] {
        acquired = second->tryLock();
        if (acquired)
            second->unlock();
    };
    std::thread(contender).join();
    EXPECT(!acquired);
    first->unlock();
    std::thread(contender).join();
    EXPECT(acquired);
    return true;
}

#include "text_contract.h"
#include "pool_contract.h"
#include "sync_contract.h"

int main()
{
    if (!poolContract() || !textAndCalendar() || !syncContract() || !processTests())
        return 1;
    if (!threadTests() || !displayTests() || !fileTests() || !watchTests() || !profileTests())
        return 1;
    std::puts("Windows host providers passed.");
}
