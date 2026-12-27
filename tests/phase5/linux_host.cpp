#include "Port/FileProvider.h"
#include "Port/LocationProvider.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <thread>
#include <unistd.h>

namespace host = dao::port;
namespace io = host::files;

#define EXPECT(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return false; } } while (false)

namespace {
struct TempDirectory
{
    char pattern[48] = "/tmp/dao-port-tests-XXXXXX";
    char *path = ::mkdtemp(pattern);
    ~TempDirectory()
    {
        std::error_code ec;
        if (path)
            std::filesystem::remove_all(path, ec);
    }
};

bool testFiles()
{
    TempDirectory temporary;
    EXPECT(temporary.path);
    const auto root = host::paths::wide(temporary.path);
    const auto folder = root + L"\\\u00c9tude";
    const auto name = folder + L"\\scene 01.ERF";
    const auto copy = folder + L"\\copy";
    EXPECT(!host::paths::executable().empty());
    EXPECT(host::paths::absolute(nullptr).empty() && host::paths::absolute(L"").empty());
    EXPECT(host::paths::wide(host::paths::utf8(name)) == name);
    EXPECT(host::paths::wide("\xC3").empty());
    EXPECT(io::createFolder(folder.c_str()) && io::createFolder(folder.c_str()));

    io::Storage watch, file, other;
    watch.openFile(folder.c_str(), {io::watchAccess, io::openExisting, 0});
    EXPECT(watch.isOpen() && !watch.startWatch(0));
    EXPECT(watch.startWatch(4096) && !watch.startWatch(4096));
    unsigned count = 0;
    EXPECT(!watch.pollWatch(&count));
    const io::Open request{io::readAccess | io::writeAccess, io::createNew, 0};
    file.openFile(name.c_str(), request);
    EXPECT(file.isOpen() && !file.startWatch(4096));
    other.openFile(name.c_str(), request);
    EXPECT(!other.isOpen());
    EXPECT(!io::createFolder(name.c_str()));
    EXPECT(file.writeBytes("abcd", 4) == 4 && file.flushFile() && file.fileSize() == 4);
    EXPECT(file.seekFile(io::end, -1) == 3);
    char data[8]{};
    EXPECT(file.readBytes(data, 8) == 1 && data[0] == 'd');
    EXPECT(file.seekFile(io::begin, 2) == 2 && file.truncateFile() == 1 && file.fileSize() == 2);
    EXPECT(file.seekFile(255, 0) == io::invalidPosition);
    file.closeFile();
    file.closeFile();
    EXPECT(!file.isOpen() && file.fileSize() == io::invalidPosition && file.truncateFile() == -1);
    EXPECT(watch.pollWatch(&count) && count > 0);
    watch.stopWatch();
    EXPECT(!watch.pollWatch(&count));
    watch.closeFile();

    int matches = 0;
    EXPECT(io::find((folder + L"\\*.erf").c_str(), [&](const io::Entry &entry) {
        if (entry.size == 2 && !entry.directory && entry.name == std::wstring(L"scene 01.ERF"))
            ++matches;
    }));
    EXPECT(matches == 1 && io::copyFile(name.c_str(), copy.c_str(), true));
    EXPECT(!io::copyFile(name.c_str(), copy.c_str(), true));
    EXPECT(io::copyFile(name.c_str(), copy.c_str(), false));
    EXPECT(!io::removeFolder(folder.c_str()));
    EXPECT(io::removeFile(copy.c_str()) && io::removeFile(name.c_str()));
    EXPECT(io::removeFolder(folder.c_str()));
    return true;
}
} // namespace

int main()
{
    if (!testFiles())
        return 1;
    std::puts("Linux host providers passed.");
}
