#include "stream.h"
#ifdef DAO_VITA
#include <psp2/kernel/threadmgr.h>
#endif
#include <stdexcept>
#include <utility>

namespace dao::vita {
AreaLoader::AreaLoader(std::string path, AreaId id, std::uint32_t textureBudget)
    : directory(std::move(path)), area(id), budget(textureBudget)
{
    start();
}

AreaLoader::AreaLoader(std::string path, std::string name, std::uint32_t textureBudget,
                       AvatarSelection selection)
    : directory(std::move(path)), resource(std::move(name)), avatar(std::move(selection)),
      budget(textureBudget)
{
    if (resource.empty()) throw std::invalid_argument("EMPTY RESOURCE");
    start();
}

void AreaLoader::start()
{
#ifdef DAO_VITA
    auto entry = [](SceSize, void *data) {
        (*static_cast<AreaLoader **>(data))->read();
        return 0;
    };
    worker = sceKernelCreateThread("DAO assets",entry,0x10000100,512*1024,0,0,nullptr);
    AreaLoader *self = this;
    if (worker >= 0 && sceKernelStartThread(worker,sizeof(self),&self) < 0) {
        sceKernelDeleteThread(worker);
        worker = -1;
    }
    if (worker < 0) read();
#else
    worker = std::thread(&AreaLoader::read,this);
#endif
}

void AreaLoader::read()
{
    try {
        pack = resource.empty() ? AssetPack::load(directory,area,true,budget)
                                : AssetPack::loadResource(directory,resource,true,budget,avatar);
    }
    catch (...) { error = std::current_exception(); }
    done.store(true,std::memory_order_release);
}

void AreaLoader::join()
{
#ifdef DAO_VITA
    if (worker >= 0) {
        while (!ready()) sceKernelDelayThread(1000);
        sceKernelWaitThreadEnd(worker,nullptr,nullptr);
        sceKernelDeleteThread(worker);
        worker = -1;
    }
#else
    if (worker.joinable()) worker.join();
#endif
}

AssetPack AreaLoader::take()
{
    join();
    if (error) std::rethrow_exception(error);
    if (pack.vertices.empty()) throw std::logic_error("AREA ALREADY TAKEN");
    return std::move(pack);
}

AreaLoader::~AreaLoader() { join(); }
} // namespace dao::vita
