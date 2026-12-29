#include "pipeline_store.h"
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <sys/stat.h>

namespace fs = std::filesystem;
using namespace dao::gfx::game;

static void require(bool ok, const char *msg)
{
    if (!ok) throw std::runtime_error(msg);
}

int main()
{
    char tmp[] = "/tmp/dao-pipelines-XXXXXX";
    require(mkdtemp(tmp), "private cache directory");
    struct Cleanup {
        const char *path;
        ~Cleanup() { std::error_code ec; fs::remove_all(path, ec); }
    } cleanup{tmp};
    require(setenv("XDG_CACHE_HOME", tmp, 1) == 0, "test path");
    unsetenv("DAO_VK_PIPELINE_CACHE");
    VkPhysicalDeviceProperties gpu{};
    gpu.vendorID = 100;
    gpu.deviceID = 200;
    gpu.driverVersion = 7;
    gpu.pipelineCacheUUID[0] = 23;
    VkPipelineCacheHeaderVersionOne vk{};
    vk.headerSize = sizeof(vk);
    vk.headerVersion = VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
    vk.vendorID = gpu.vendorID;
    vk.deviceID = gpu.deviceID;
    std::memcpy(vk.pipelineCacheUUID, gpu.pipelineCacheUUID, VK_UUID_SIZE);
    store::Blob first(sizeof(vk) + 2048, 42);
    std::memcpy(first.data(), &vk, sizeof(vk));
    require(store::load(gpu).empty(), "cold start");
    require(store::save(gpu, first) && store::load(gpu) == first, "round trip");
    auto changed = gpu;
    ++changed.pipelineCacheUUID[0];
    require(store::load(changed).empty() && !store::save(changed, first), "different UUID");
    changed = gpu;
    ++changed.driverVersion;
    require(store::load(changed).empty(), "different driver");
    changed = gpu;
    ++changed.vendorID;
    require(store::load(changed).empty() && !store::save(changed, first), "different vendor");
    changed = gpu;
    ++changed.deviceID;
    require(store::load(changed).empty() && !store::save(changed, first), "different device");

    const fs::path folder = fs::path(tmp) / "modern-dao";
    const auto file = fs::directory_iterator(folder)->path();
    auto second = first;
    ++second.back();
    require(!setenv("DAO_VK_PIPELINE_CACHE", "0", 1), "disable cache");
    require(store::load(gpu).empty() && !store::save(gpu, second), "disabled");
    unsetenv("DAO_VK_PIPELINE_CACHE");
    require(store::load(gpu) == first, "untouched while disabled");
    require(store::save(gpu, second) && store::load(gpu) == second, "replace");
    {
        std::fstream out(file, std::ios::binary | std::ios::in | std::ios::out);
        out.seekp(-1, std::ios::end);
        out.put(0);
    }
    require(store::load(gpu).empty(), "damaged cache");
    fs::resize_file(file, store::limit + 128);
    require(store::load(gpu).empty(), "oversize");
    fs::resize_file(file, 3);
    require(store::load(gpu).empty(), "truncated");
    require(store::save(gpu, first), "recover from corruption");
    const auto other = folder / "other";
    fs::rename(file, other);
    fs::create_symlink(other, file);
    require(store::load(gpu).empty(), "symlink");
    require(store::save(gpu, second) && !fs::is_symlink(file), "replace link");
    require(chmod(folder.c_str(), 0777) == 0, "set test mode");
    require(store::load(gpu).empty() && !store::save(gpu, second), "shared writable directory");
    require(chmod(folder.c_str(), 0700) == 0, "restore test mode");
    fs::remove(file);
    fs::rename(other, file);
    require(store::load(gpu) == first, "link target untouched");
}
