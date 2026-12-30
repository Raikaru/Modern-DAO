#pragma once
#include "assets.h"
#include <atomic>
#include <exception>
#ifndef DAO_VITA
#include <thread>
#endif

namespace dao::vita {
// Loading thread owns the staging pack until join. All Box3D and graphics
// resources remain on the main thread. One load at a time bounds peak RAM.
class AreaLoader {
public:
    AreaLoader(std::string directory, AreaId area, std::uint32_t textureBudget = 0);
    AreaLoader(std::string directory, std::string resource, std::uint32_t textureBudget = 0,
               AvatarSelection avatar = {});
    ~AreaLoader();
    AreaLoader(const AreaLoader &) = delete;
    AreaLoader &operator=(const AreaLoader &) = delete;
    bool ready() const { return done.load(std::memory_order_acquire); }
    AssetPack take();

private:
    void start();
    void read();
    void join();
    std::string directory, resource;
    AvatarSelection avatar;
    AreaId area = AreaId::forest;
    std::uint32_t budget;
    std::exception_ptr error;
    std::atomic<bool> done{false};
    AssetPack pack;
#ifdef DAO_VITA
    int worker = -1;
#else
    std::thread worker;
#endif
};
} // namespace dao::vita
