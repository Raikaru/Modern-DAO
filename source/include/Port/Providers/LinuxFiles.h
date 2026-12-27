#pragma once
#include "Port/Files.h"
#include "Port/Providers/LinuxLocations.h"
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <memory>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace dao { namespace port { namespace files {
inline std::FILE *openStream(const wchar_t *name, Mode mode)
{
    const auto path = paths::native(name);
    return path.empty() ? nullptr : std::fopen(path.c_str(), mode == Mode::Read ? "rb" : "wb");
}

using ByteCount = std::uint32_t;

class Storage
{
    int fd = -1;
    int notifications = -1;
    std::string directory;
    std::vector<unsigned char> buffer;

  public:
    Storage() = default;
    Storage(const Storage &) = delete;
    Storage &operator=(const Storage &) = delete;
    ~Storage() { closeFile(); }
    bool isOpen() const { return fd >= 0; }

    void openFile(const wchar_t *name, Open request)
    {
        const auto path = paths::native(name);
        if (path.empty() || isOpen())
            return;
        if (request.access == watchAccess)
        {
            fd = ::open(path.c_str(), O_CLOEXEC | O_RDONLY | O_DIRECTORY);
            if (fd >= 0)
                directory = "/proc/self/fd/" + std::to_string(fd);
            return;
        }

        int flags = O_CLOEXEC;
        if (request.access == readAccess)
            flags |= O_RDONLY;
        else if (request.access == writeAccess)
            flags |= O_WRONLY;
        else if (request.access == (readAccess | writeAccess))
            flags |= O_RDWR;
        else
            return;
        switch (request.disposition)
        {
        case createNew: flags |= O_CREAT | O_EXCL; break;
        case createAlways: flags |= O_CREAT | O_TRUNC; break;
        case openAlways: flags |= O_CREAT; break;
        case openExisting: break;
        default: return;
        }
        fd = ::open(path.c_str(), flags, 0666);
        if (fd < 0)
            return;
        struct stat info{};
        if (::fstat(fd, &info) || S_ISDIR(info.st_mode))
        {
            closeFile();
            return;
        }
        if (request.access == readAccess && (request.hint == 0 || request.hint == 1))
            ::posix_fadvise(fd, 0, 0, request.hint ? POSIX_FADV_RANDOM : POSIX_FADV_SEQUENTIAL);
    }

    std::uint32_t seekFile(unsigned char origin, std::int64_t delta)
    {
        int mode = 0;
        switch (origin)
        {
        case begin: mode = SEEK_SET; break;
        case current: mode = SEEK_CUR; break;
        case end: mode = SEEK_END; break;
        default: return invalidPosition;
        }
        const auto pos = ::lseek(fd, delta, mode);
        return pos < 0 ? invalidPosition : static_cast<std::uint32_t>(pos);
    }
    std::uint32_t fileSize() const
    {
        struct stat info{};
        return ::fstat(fd, &info) != 0 ? invalidPosition : static_cast<std::uint32_t>(info.st_size);
    }
    int truncateFile()
    {
        if (!isOpen())
            return -1;
        const auto pos = ::lseek(fd, 0, SEEK_CUR);
        return pos >= 0 && ::ftruncate(fd, pos) == 0;
    }
    bool flushFile() { return isOpen() && ::fsync(fd) == 0; }

    ByteCount readBytes(void *data, std::uint32_t count)
    {
        if (!isOpen() || !data || !count)
            return 0;
        ByteCount total = 0;
        auto *bytes = static_cast<unsigned char *>(data);
        while (total < count)
        {
            const auto n = ::read(fd, bytes + total, count - total);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            total += static_cast<ByteCount>(n);
        }
        return total;
    }

    ByteCount writeBytes(const void *data, std::uint32_t count)
    {
        if (!isOpen() || !data || !count)
            return 0;
        ByteCount total = 0;
        const auto *bytes = static_cast<const unsigned char *>(data);
        while (total < count)
        {
            const auto n = ::write(fd, bytes + total, count - total);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            total += static_cast<ByteCount>(n);
        }
        return total;
    }

    bool startWatch(unsigned capacity)
    {
        if (!isOpen() || directory.empty() || !capacity || notifications >= 0)
            return false;
        // A read must hold at least one complete event, including a long filename.
        buffer.resize((std::max)(capacity, 4096u));
        notifications = ::inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
        if (notifications < 0)
            return false;
        const auto mask = IN_CREATE | IN_MOVED_TO | IN_MOVED_FROM | IN_MODIFY | IN_DELETE |
                          IN_DELETE_SELF | IN_MOVE_SELF | IN_CLOSE_WRITE;
        if (::inotify_add_watch(notifications, directory.c_str(), mask) >= 0)
            return true;
        stopWatch();
        return false;
    }

    void *pollWatch(unsigned *size)
    {
        // DirectorySource only tests whether the borrowed batch is non-empty,
        // then rescans. Event bytes are private to the host.
        if (!size || notifications < 0)
            return nullptr;
        ssize_t n;
        do { n = ::read(notifications, buffer.data(), buffer.size()); }
        while (n < 0 && errno == EINTR);
        if (n <= 0)
            return nullptr;
        *size = static_cast<unsigned>(n);
        return buffer.data();
    }

    void stopWatch()
    {
        if (notifications >= 0)
            ::close(notifications);
        notifications = -1;
        buffer.clear();
    }
    void closeFile()
    {
        stopWatch();
        if (isOpen())
            ::close(fd);
        fd = -1;
        directory.clear();
    }
};

inline bool setWorkingDirectory(const wchar_t *name)
{
    return ::chdir(paths::native(name).c_str()) == 0;
}
inline bool removeFile(const wchar_t *name) { return ::unlink(paths::native(name).c_str()) == 0; }
inline bool removeFolder(const wchar_t *name) { return ::rmdir(paths::native(name).c_str()) == 0; }
inline bool copyFile(const wchar_t *source, const wchar_t *target, bool exclusive)
{
    using namespace std::filesystem;
    std::error_code ec;
    const auto mode = exclusive ? copy_options::none : copy_options::overwrite_existing;
    return copy_file(paths::native(source), paths::native(target), mode, ec);
}
inline bool createFolder(const wchar_t *name)
{
    const auto path = paths::native(name);
    if (::mkdir(path.c_str(), 0777) == 0)
        return true;
    struct stat info{};
    return errno == EEXIST && ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

template <class Visit>
bool find(const wchar_t *search, Visit visit)
{
    const auto query = paths::native(search);
    if (query.empty())
        return false;
    const auto split = query.find_last_of('/');
    const auto folder = split == std::string::npos ? "." : query.substr(0, split + 1);
    auto pattern = query.substr(split == std::string::npos ? 0 : split + 1);
    if (pattern == "*.*")
        pattern = "*";
    struct CloseDirectory { void operator()(DIR *dir) const { ::closedir(dir); } };
    std::unique_ptr<DIR, CloseDirectory> dir(::opendir(folder.c_str()));
    if (!dir)
        return false;
    bool found = false;
    for (;;)
    {
        errno = 0;
        const auto *record = ::readdir(dir.get());
        if (!record)
            return !errno && (found || pattern == "*");
        const std::string name(record->d_name);
        if (name == "." || name == ".." || ::fnmatch(pattern.c_str(), name.c_str(), FNM_CASEFOLD))
            continue;
        struct stat info{};
        if (::fstatat(::dirfd(dir.get()), name.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0)
            continue;
        const auto text = paths::wide(name);
        if (text.empty())
            continue;
        const bool directory = S_ISDIR(info.st_mode);
        visit(Entry{text.c_str(), directory, directory ? 0u : static_cast<std::uint32_t>(info.st_size),
                    static_cast<std::uint64_t>(info.st_mtime)});
        found = true;
    }
}
}}} // namespace dao::port::files
