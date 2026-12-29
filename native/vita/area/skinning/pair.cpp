#include "pair.h"
#include <algorithm>
#include <utility>

#ifdef DAO_VITA
#include <atomic>
#include <psp2/kernel/threadmgr.h>
#else
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>
#endif

namespace dao::vita::skinning {
namespace {
// A single producer and consumer alternate. A late notification can
// arrive after wait() saw the published flag. The flag is authoritative.
class Signal {
public:
#ifdef DAO_VITA
    Signal() : semaphore(sceKernelCreateSema("DAO skinning", 0, 0, 1, nullptr)) {}
    ~Signal() { if (valid()) sceKernelDeleteSema(semaphore); }
    bool valid() const { return semaphore >= 0; }

    void post()
    {
        pending.store(true, std::memory_order_release);
        sceKernelSignalSema(semaphore, 1);
    }
    void wait()
    {
        while (!pending.exchange(false, std::memory_order_acquire))
            sceKernelWaitSema(semaphore, 1, nullptr);
    }
private:
    SceUID semaphore;
    std::atomic<bool> pending{false};
#else
    void post()
    {
        std::lock_guard<std::mutex> lock(mutex);
        pending = true;
        event.notify_one();
    }
    void wait()
    {
        std::unique_lock<std::mutex> lock(mutex);
        event.wait(lock, [&] { return pending; });
        pending = false;
    }
private:
    std::mutex mutex;
    std::condition_variable event;
    bool pending = false;
#endif
};
} // namespace

struct Pair::Worker {
    std::vector<Part> parts;
    unsigned split = 0;
    Signal start, complete;
    bool stopping = false;
    const Palette *pose = nullptr;
    unsigned bones = 0;
    bool neon = false;
#ifdef DAO_VITA
    SceUID thread = -1;
#else
    std::thread thread;
#endif

    explicit Worker(std::vector<Part> input) : parts(std::move(input))
    {
        // The companion can cost more than the player. Choose a fixed
        // mesh boundary nearest half the actual transform count.
        std::size_t total = 0, prefix = 0, best = std::size_t(-1);
        for (const auto &part : parts) total += part.bind->transforms();
        for (unsigned i = 1; i < parts.size(); ++i) {
            prefix += parts[i-1].bind->transforms();
            const auto load = std::max(prefix, total - prefix);
            if (load < best) {
                best = load;
                split = i;
            }
        }
    }

    bool launch()
    {
#ifdef DAO_VITA
        if (!start.valid() || !complete.valid()) return false;
        auto entry = [](SceSize, void *args) {
            (*static_cast<Worker **>(args))->run();
            return 0;
        };
        thread = sceKernelCreateThread("DAO party",entry,0x10000100,64*1024,0,0,nullptr);
        if (thread < 0) return false;
        Worker *self = this;
        if (sceKernelStartThread(thread,sizeof(self),&self) < 0) {
            sceKernelDeleteThread(thread);
            thread = -1;
            return false;
        }
#else
        try { thread = std::thread(&Worker::run, this); }
        catch (const std::system_error &) { return false; }
#endif
        return true;
    }

    ~Worker()
    {
#ifdef DAO_VITA
        if (thread < 0) return;
#else
        if (!thread.joinable()) return;
#endif
        stopping = true;
        start.post();
#ifdef DAO_VITA
        sceKernelWaitThreadEnd(thread, nullptr, nullptr);
        sceKernelDeleteThread(thread);
#else
        thread.join();
#endif
    }

    void skin(unsigned first, unsigned end) const
    {
        for (unsigned i = first; i < end; ++i) {
            const auto &part = parts[i];
            part.bind->update(part.weights, part.output, pose, bones, neon);
            if (!++*part.revision) ++*part.revision;
        }
    }

    void run()
    {
        for (;;) {
            start.wait();
            if (stopping) return;
            skin(split, unsigned(parts.size()));
            complete.post();
        }
    }
};

Pair::Pair(std::vector<Part> parts) : worker(std::make_unique<Worker>(std::move(parts))) {}
Pair::~Pair() = default;

std::unique_ptr<Pair> Pair::create(std::vector<Part> parts)
{
    if (parts.size() < 2) return {};
    auto pair = std::unique_ptr<Pair>(new Pair(std::move(parts)));
    if (!pair->worker->launch()) return {};
    return pair;
}

void Pair::update(const Palette *pose, unsigned boneCount, bool neon)
{
    auto &w = *worker;
    w.pose = pose;
    w.bones = boneCount;
    w.neon = neon;
    w.start.post();
    w.skin(0, w.split);
    w.complete.wait();
}
} // namespace dao::vita::skinning
