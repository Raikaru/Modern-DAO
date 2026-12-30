#include "reader.h"
#include "layout.h"

#include <algorithm>
#include <atomic>
#include <stdexcept>
#ifdef DAO_VITA
#include <psp2/io/fcntl.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#endif

namespace dao::vita::texture_cache {
namespace {
// Each reader has a dedicated descriptor. On Vita both opening and reading
// bypass newlib FILE state, and no allocations happen on the I/O thread.
class Archive {
public:
    explicit Archive(const Prepared &p) : base(p.textureOffset), buffer(transferBytes)
    {
        const auto end = base + (p.textureBytes-p.attachedBytes);
#ifdef DAO_VITA
        file = sceIoOpen(p.path.c_str(), SCE_O_RDONLY, 0);
        if (file < 0) throw std::runtime_error("Texture archive unavailable");
        if (sceIoLseek32(file, 0, SCE_SEEK_END) != long(end)) {
            sceIoClose(file);
#else
        file = std::fopen(p.path.c_str(), "rb");
        if (!file) throw std::runtime_error("Texture archive unavailable");
        if (std::fseek(file, 0, SEEK_END) || std::ftell(file) != long(end)) {
            std::fclose(file);
#endif
            throw std::runtime_error("Texture archive size changed");
        }
    }

    ~Archive()
    {
#ifdef DAO_VITA
        sceIoClose(file);
#else
        std::fclose(file);
#endif
    }

    void load(Batch &batch)
    {
        // Consecutive requests often come from one material family. Issue
        // one contiguous read when their ranges touch and fit the buffer.
        for (unsigned i = 0; i < batch.count;) {
            auto &job = batch.jobs[i];
            if (job.source.bytes > transferBytes) {
                job.success = loadLarge(job);
                ++i;
                continue;
            }
            unsigned last = i + 1, bytes = job.source.bytes;
            while (last < batch.count) {
                const auto &next = batch.jobs[last].source;
                if (next.offset != job.source.offset + bytes || next.bytes > transferBytes - bytes) break;
                bytes += next.bytes;
                ++last;
            }
            const bool ok = read(job.source.offset, bytes);
            while (i < last) {
                auto &part = batch.jobs[i++];
                if (ok) swizzle(part.source, buffer.data() + (part.source.offset - job.source.offset),
                                part.destination);
                part.success = ok;
            }
        }
    }

private:
#ifdef DAO_VITA
    SceUID file;
#else
    std::FILE *file;
#endif
    unsigned base;
    std::vector<std::uint8_t> buffer;

    bool read(unsigned offset, unsigned bytes)
    {
#ifdef DAO_VITA
        unsigned done = 0;
        while (done < bytes) {
            const auto n = sceIoPread(file, buffer.data() + done, bytes - done, base + offset + done);
            if (n <= 0) return false;
            done += unsigned(n);
        }
        return true;
#else
        return !std::fseek(file, long(base + offset), SEEK_SET) &&
               std::fread(buffer.data(), 1, bytes, file) == bytes;
#endif
    }

    bool loadLarge(const Transfer &job)
    {
        auto t = job.source;
        auto *dst = job.destination;
        while (t.bytes > transferBytes) {
            const Level l = level(t.width, t.height, t.format);
            const unsigned stride = l.columns * l.bytes;
            // All dimensions and the staging size are powers of two.
            const unsigned rows = std::min(l.rows, transferBytes / stride);
            for (unsigned y = 0; y < l.rows; y += rows) {
                if (!read(t.offset + y * stride, rows * stride)) return false;
                swizzleRows(l, y, rows, buffer.data(), dst);
            }
            t = smaller(t);
            dst += l.size();
        }
        if (t.bytes) {
            if (!read(t.offset, t.bytes)) return false;
            swizzle(t, buffer.data(), dst);
        }
        return true;
    }
};
} // namespace

void readTails(Prepared &p, const std::vector<std::uint8_t> &attached)
{
    Archive archive(p);
    const auto end = p.textureBytes-p.attachedBytes;
    Batch batch;
    for (unsigned i = 0; i < p.tails.size(); ++i) {
        const auto &original = p.originals[i];
        auto source = p.tails[i];
        auto *dst = p.resident.data() + source.offset;
        source.offset = original.offset + original.bytes - source.bytes;
        if (source.offset>=end)
            swizzle(source,attached.data()+(source.offset-end),dst);
        else
            batch.jobs[batch.count++] = {i, source, dst};
        if (batch.count && (batch.count==maxRequests || i+1==p.tails.size())) {
            archive.load(batch);
            for (unsigned j = 0; j < batch.count; ++j)
                if (!batch.jobs[j].success) throw std::runtime_error("Short texture tail read");
            batch.count = 0;
        }
    }
}

struct Reader::Worker {
    Archive archive;
    Batch &batch;
    std::atomic<bool> busy{false}, stopping{false}, failed{false};
#ifdef DAO_VITA
    SceUID semaphore = -1, thread = -1;
#else
    std::mutex mutex;
    std::condition_variable event;
    std::thread thread;
#endif

    Worker(const Prepared &p, Batch &jobs) : archive(p), batch(jobs)
    {
#ifdef DAO_VITA
        auto entry = [](SceSize, void *args) {
            (*static_cast<Worker **>(args))->run();
            return 0;
        };
        semaphore = sceKernelCreateSema("DAO texture jobs", 0, 0, 2, nullptr);
        if (semaphore < 0) throw std::runtime_error("Texture semaphore unavailable");
        thread = sceKernelCreateThread("DAO textures", entry, 0x10000100, workerStackBytes, 0, 0, nullptr);
        Worker *self = this;
        if (thread < 0 || sceKernelStartThread(thread, sizeof(self), &self) < 0) {
            if (thread >= 0) sceKernelDeleteThread(thread);
            sceKernelDeleteSema(semaphore);
            throw std::runtime_error("Texture worker unavailable");
        }
#else
        thread = std::thread(&Worker::run, this);
#endif
    }

    ~Worker()
    {
        stopping.store(true, std::memory_order_release);
        wake();
#ifdef DAO_VITA
        sceKernelWaitThreadEnd(thread, nullptr, nullptr);
        sceKernelDeleteThread(thread);
        sceKernelDeleteSema(semaphore);
#else
        thread.join();
#endif
    }

    void wake()
    {
#ifdef DAO_VITA
        if (sceKernelSignalSema(semaphore, 1) < 0) failed.store(true, std::memory_order_release);
#else
        std::lock_guard<std::mutex> lock(mutex);
        event.notify_one();
#endif
    }

    void run()
    {
        for (;;) {
#ifdef DAO_VITA
            if (sceKernelWaitSema(semaphore, 1, nullptr) < 0) {
                failed.store(true, std::memory_order_release);
                return;
            }
#else
            {
                std::unique_lock<std::mutex> lock(mutex);
                event.wait(lock, [&] { return stopping.load() || busy.load(); });
            }
#endif
            if (stopping.load(std::memory_order_acquire)) return;
            if (!busy.load(std::memory_order_acquire)) continue;
            archive.load(batch);
            busy.store(false, std::memory_order_release);
        }
    }
};

Reader::Reader(const Prepared &p) : worker(std::make_unique<Worker>(p, batch)) {}
Reader::~Reader() = default;

bool Reader::ready() const
{
    if (worker->failed.load(std::memory_order_acquire))
        throw std::runtime_error("Texture worker communication failed");
    return !worker->busy.load(std::memory_order_acquire);
}

void Reader::start()
{
    worker->busy.store(true, std::memory_order_release);
    worker->wake();
}
} // namespace dao::vita::texture_cache
