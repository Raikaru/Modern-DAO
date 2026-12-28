#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "gfx/GThreads.h"

// The GFC headers still select their Win64 layout. Keep GLock's storage
// private and let pthreads perform blocking and owner tracking.
GLock::GLock(UInt) : hSemaphore(new std::recursive_mutex), SpinMax(0), RecursiveLockCount(0)
{
}
GLock::~GLock()
{
    delete static_cast<std::recursive_mutex *>(hSemaphore);
}
void GLock::Lock()
{
    static_cast<std::recursive_mutex *>(hSemaphore)->lock();
}
void GLock::Unlock()
{
    static_cast<std::recursive_mutex *>(hSemaphore)->unlock();
}

class GMutexImpl
{
  public:
    explicit GMutexImpl(bool allowRecursive) : recursive(allowRecursive)
    {
    }
    std::mutex state;
    std::condition_variable free;
    std::thread::id owner;
    unsigned depth = 0;
    bool recursive;
    bool available() const
    {
        return !depth || (recursive && owner == std::this_thread::get_id());
    }
    bool acquire(bool block)
    {
        std::unique_lock<std::mutex> guard(state);
        if (block)
            free.wait(guard, [this] { return available(); });
        if (!available())
            return false;
        ++depth;
        owner = std::this_thread::get_id();
        return true;
    }
};
GMutex::GMutex(bool recursive, bool multiWait) : GWaitable(multiWait), pImpl(new GMutexImpl(recursive))
{
}
GMutex::~GMutex()
{
    delete pImpl;
}
void GMutex::Lock()
{
    pImpl->acquire(true);
}
bool GMutex::TryLock()
{
    return pImpl->acquire(false);
}
void GMutex::Unlock()
{
    CallableHandlers callbacks;
    {
        std::lock_guard<std::mutex> guard(pImpl->state);
        if (!pImpl->depth || pImpl->owner != std::this_thread::get_id())
            std::terminate();
        if (--pImpl->depth)
            return;
        GetCallableHandlers(&callbacks);
        pImpl->owner = {};
        pImpl->free.notify_one();
    }
    callbacks.CallWaitHandlers();
}
bool GMutex::IsLockedByAnotherThread()
{
    std::lock_guard<std::mutex> guard(pImpl->state);
    return !pImpl->available();
}
bool GMutex::IsSignaled() const
{
    std::lock_guard<std::mutex> guard(pImpl->state);
    return !pImpl->depth;
}
GAcquireInterface *GMutex::GetAcquireInterface()
{
    return this;
}
bool GMutex::CanAcquire()
{
    return !IsLockedByAnotherThread();
}
bool GMutex::TryAcquire()
{
    return TryLock();
}
bool GMutex::TryAcquireCommit()
{
    return true;
}
bool GMutex::TryAcquireCancel()
{
    Unlock();
    return true;
}

class GWaitConditionImpl
{
  public:
    std::condition_variable_any changed;
    struct UnlockAll
    {
        GMutex *mutex;
        unsigned depth;
        void unlock()
        {
            for (unsigned i = 0; i < depth; ++i)
                mutex->Unlock();
        }
        void lock()
        {
            for (unsigned i = 0; i < depth; ++i)
                mutex->Lock();
        }
    };
    bool wait(GMutex *m, UInt ms)
    {
        if (!m)
            return false;
        UnlockAll held{m, 0};
        {
            std::lock_guard<std::mutex> guard(m->pImpl->state);
            if (m->pImpl->owner != std::this_thread::get_id())
                return false;
            held.depth = m->pImpl->depth;
        }
        if (ms == GFC_WAIT_INFINITE)
        {
            changed.wait(held);
            return true;
        }
        return changed.wait_for(held, std::chrono::milliseconds(ms)) != std::cv_status::timeout;
    }
};
GWaitCondition::GWaitCondition() : pImpl(new GWaitConditionImpl)
{
}
GWaitCondition::~GWaitCondition()
{
    delete pImpl;
}
bool GWaitCondition::Wait(GMutex *m, UInt ms)
{
    return pImpl->wait(m, ms);
}
void GWaitCondition::Notify()
{
    pImpl->changed.notify_one();
}
void GWaitCondition::NotifyAll()
{
    pImpl->changed.notify_all();
}
