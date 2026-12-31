#include "pipeline_store.h"
#include <cstdint>
#include <cstdio>
#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#ifdef _WIN32
#include <fstream>
#include <process.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace dao::gfx::game::store {
namespace {
namespace fs = std::filesystem;
#ifndef _WIN32
struct File {
    int fd;
    explicit File(int n) : fd(n) {}
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    ~File() { if (fd >= 0) ::close(fd); }
};
#endif

fs::path directory()
{
    if (const char *enabled = std::getenv("DAO_VK_PIPELINE_CACHE"); enabled && !std::strcmp(enabled, "0"))
        return {};
    fs::path root;
#ifdef _WIN32
    if (const wchar_t *local = _wgetenv(L"LOCALAPPDATA")) root = local;
    return root.is_absolute() ? root / "modern-dao" : fs::path{};
}
#else
    if (const char *xdg = std::getenv("XDG_CACHE_HOME")) root = xdg;
    if (!root.is_absolute()) {
        const char *home = std::getenv("HOME");
        if (!home || !fs::path(home).is_absolute()) return {};
        root = fs::path(home) / ".cache";
    }
    return root / "modern-dao";
}
#endif

std::string filename(const VkPhysicalDeviceProperties &gpu)
{
    return "pipelines-" + std::to_string(gpu.vendorID) + "-" + std::to_string(gpu.deviceID) + ".bin";
}

#ifndef _WIN32
bool owned(const File &file, mode_t type, struct stat &s)
{
    return file.fd >= 0 && !fstat(file.fd, &s) && (s.st_mode & S_IFMT) == type &&
           s.st_uid == geteuid() && !(s.st_mode & (S_IWGRP | S_IWOTH));
}
#endif

bool compatible(const VkPhysicalDeviceProperties &gpu, const Blob &bytes)
{
    VkPipelineCacheHeaderVersionOne h{};
    if (bytes.size() <= sizeof(h) || bytes.size() > limit) return false;
    std::memcpy(&h, bytes.data(), sizeof(h));
    return h.headerSize == sizeof(h) && h.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           h.vendorID == gpu.vendorID && h.deviceID == gpu.deviceID &&
           !std::memcmp(h.pipelineCacheUUID, gpu.pipelineCacheUUID, VK_UUID_SIZE);
}

// Check the complete file for accidental corruption before giving it to the driver.
using Header = std::array<std::uint32_t, 4>;
Header header(const VkPhysicalDeviceProperties &gpu, const Blob &bytes)
{
    std::uint32_t sum = 2166136261u;
    for (auto c : bytes) sum = (sum ^ c) * 16777619u;
    return {0x314f4144, gpu.driverVersion, static_cast<std::uint32_t>(bytes.size()), sum};
}
} // namespace

#ifdef _WIN32
// The profile folder belongs to the signed-in user, so no ownership checks.
Blob load(const VkPhysicalDeviceProperties &gpu) noexcept
try {
    const auto path = directory();
    if (path.empty()) return {};
    std::ifstream file(path / filename(gpu), std::ios::binary | std::ios::ate);
    if (!file) return {};
    const auto size = static_cast<std::size_t>(file.tellg());
    if (size <= sizeof(Header) || size > limit + sizeof(Header)) return {};
    Header h{};
    Blob bytes(size - sizeof(h));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(&h), sizeof(h)) ||
        !file.read(reinterpret_cast<char *>(bytes.data()), bytes.size()) ||
        !compatible(gpu, bytes) || h != header(gpu, bytes)) return {};
    return bytes;
} catch (...) { return {}; }

bool save(const VkPhysicalDeviceProperties &gpu, const Blob &bytes) noexcept
try {
    const auto path = directory();
    if (path.empty() || !compatible(gpu, bytes)) return false;
    fs::create_directories(path);
    const auto name = path / filename(gpu);
    auto temp = name;
    temp += "." + std::to_string(_getpid()) + ".tmp";
    const Header h = header(gpu, bytes);
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char *>(&h), sizeof(h));
        file.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
        if (!file) return false;
    }
    fs::rename(temp, name);
    return true;
} catch (...) { return false; }
#else
Blob load(const VkPhysicalDeviceProperties &gpu) noexcept
try {
    const auto path = directory();
    if (path.empty()) return {};
    File dir(open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct stat s{};
    if (!owned(dir, S_IFDIR, s)) return {};
    File file(openat(dir.fd, filename(gpu).c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC));
    if (!owned(file, S_IFREG, s) || s.st_size <= static_cast<off_t>(sizeof(Header)) ||
        s.st_size > static_cast<off_t>(limit + sizeof(Header))) return {};
    Header h{};
    Blob bytes(s.st_size - sizeof(h));
    if (read(file.fd, &h, sizeof(h)) != sizeof(h) ||
        read(file.fd, bytes.data(), bytes.size()) != static_cast<ssize_t>(bytes.size()) ||
        !compatible(gpu, bytes) || h != header(gpu, bytes)) return {};
    return bytes;
} catch (...) { return {}; }

bool save(const VkPhysicalDeviceProperties &gpu, const Blob &bytes) noexcept
try {
    const auto path = directory();
    if (path.empty() || !compatible(gpu, bytes)) return false;
    fs::create_directories(path.parent_path());
    mkdir(path.c_str(), 0700);
    File dir(open(path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct stat s{};
    if (!owned(dir, S_IFDIR, s)) return false;
    const auto name = filename(gpu);
    const auto temp = name + "." + std::to_string(getpid()) + ".tmp";
    File file(openat(dir.fd, temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (file.fd < 0) return false;
    const Header h = header(gpu, bytes);
    // Each launch writes a complete snapshot. Readers see either snapshot,
    // even when two game processes exit at the same time.
    if (write(file.fd, &h, sizeof(h)) == sizeof(h) &&
        write(file.fd, bytes.data(), bytes.size()) == static_cast<ssize_t>(bytes.size()) &&
        !renameat(dir.fd, temp.c_str(), dir.fd, name.c_str())) return true;
    unlinkat(dir.fd, temp.c_str(), 0);
    return false;
} catch (...) { return false; }
#endif
} // namespace dao::gfx::game::store
