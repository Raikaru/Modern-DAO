#pragma once

#include <exception>
#ifdef DAO_VITA
#include <atomic>
#include <psp2/kernel/threadmgr.h>
#else
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>
#endif

namespace dao::vita {
// One persistent worker and a single in-flight task per client. The
// owner changes inputs only between runs and waits on every exit path.
class AreaWorker {
    class Signal {
    public:
#ifdef DAO_VITA
        Signal() : semaphore(sceKernelCreateSema("DAO worker",0,0,1,nullptr)) {}
        ~Signal() { if (valid()) sceKernelDeleteSema(semaphore); }
        bool valid() const { return semaphore >= 0; }
        void post()
        {
            pending.store(true,std::memory_order_release);
            sceKernelSignalSema(semaphore,1);
        }
        void wait()
        {
            // The notification may arrive after the published flag.
            while (!pending.exchange(false,std::memory_order_acquire))
                sceKernelWaitSema(semaphore,1,nullptr);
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
            event.wait(lock,[&] { return pending; });
            pending = false;
        }
    private:
        std::mutex mutex;
        std::condition_variable event;
        bool pending = false;
#endif
    };

public:
    static constexpr unsigned stackBytes = 64*1024;

    class Run {
    public:
        explicit Run(AreaWorker *w) : worker(w)
        {
            if (worker) worker->start.post();
        }
        Run(const Run &) = delete;
        Run &operator=(const Run &) = delete;
        ~Run() { if (worker) worker->complete.wait(); }

        void wait()
        {
            if (!worker) return;
            worker->complete.wait();
            auto error = worker->failure;
            worker = nullptr;
            if (error) std::rethrow_exception(error);
        }
    private:
        AreaWorker *worker;
    };

    using Task = void (*)(void *);
    bool launch(const char *name, void *owner, Task function)
    {
        target = owner;
        task = function;
#ifdef DAO_VITA
        if (!start.valid() || !complete.valid()) return false;
        auto entry = [](SceSize, void *args) {
            (*static_cast<AreaWorker **>(args))->run();
            return 0;
        };
        thread = sceKernelCreateThread(name,entry,0x10000100,stackBytes,0,0,nullptr);
        if (thread < 0) return false;
        AreaWorker *self = this;
        if (sceKernelStartThread(thread,sizeof(self),&self) < 0) {
            sceKernelDeleteThread(thread);
            thread = -1;
            return false;
        }
#else
        (void)name;
        try { thread = std::thread(&AreaWorker::run,this); }
        catch (const std::system_error &) { return false; }
#endif
        return true;
    }

    ~AreaWorker()
    {
#ifdef DAO_VITA
        if (thread < 0) return;
#else
        if (!thread.joinable()) return;
#endif
        stopping = true;
        start.post();
#ifdef DAO_VITA
        sceKernelWaitThreadEnd(thread,nullptr,nullptr);
        sceKernelDeleteThread(thread);
#else
        thread.join();
#endif
    }

private:
    void run()
    {
        for (;;) {
            start.wait();
            if (stopping) return;
            failure = nullptr;
            try { task(target); }
            catch (...) { failure = std::current_exception(); }
            complete.post();
        }
    }

    Signal start, complete;
    bool stopping = false;
    void *target = nullptr;
    Task task = nullptr;
    std::exception_ptr failure;
#ifdef DAO_VITA
    SceUID thread = -1;
#else
    std::thread thread;
#endif
};
} // namespace dao::vita
