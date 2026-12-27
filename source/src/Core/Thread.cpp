#include "PCH/CorePCH.h"
#include "Multithreading/ThreadManager.h"
#include "Multithreading/Task.h"
#include "Multithreading/Thread.h"
#include "Multithreading/ScopedLock.h"
#include "Port/Time.h"
#undef Yield

namespace Multithreading
{
// FUNCTION: 0x004E6160
void Yield()
{
    ::dao::port::Time::yield();
}
} // namespace Multithreading

namespace Multithreading
{
void Sleep(unsigned int ms);
}

// FUNCTION: 0x004E6170
void Multithreading::Sleep(unsigned int ms)
{
    ::dao::port::Time::delay(ms);
}

// FUNCTION: 0x004E6180
int Multithreading::Thread::ThreadProc(void *param)
{
    return static_cast<Multithreading::Thread *>(param)->Run();
}

// FUNCTION: 0x004E6190
Multithreading::Thread::Thread(unsigned int index, const ECBase::ECString &n, bool firstThread, bool b, bool suspended)
    : name(n), mutex(true, 0)
{
    threadIndex = index;
    unk50 = false;
    finishSignaled = false;
    isFirstThread = firstThread;
    unk53 = b;
    waitingForFinalTask = false;
    self = this;
    threadId = 0;
    threadHandle = ::dao::port::threads::start<ThreadProc>(this, suspended, threadId);
}

// FUNCTION: 0x004E6240
bool Multithreading::Thread::Resume()
{
    return ::dao::port::threads::resume(threadHandle);
}

// FUNCTION: 0x004E6260
bool Multithreading::Thread::Finish()
{
    Multithreading::ScopedLock lock(&mutex, false);
    while (!lock.Lock(-1))
        ;
    finishSignaled = 1;
    lock.Unlock();
    return true;
}

// FUNCTION: 0x004E62E0
bool Multithreading::Thread::WaitForExit()
{
    return ::dao::port::threads::wait(threadHandle, 10000);
}

// FUNCTION: 0x004E6300
Multithreading::Thread::~Thread()
{
    Finish();
    ::dao::port::threads::close(threadHandle);
}

// FUNCTION: 0x004E63A0
int Multithreading::Thread::Run()
{
    ThreadManager *mgr = ThreadManager::Get();
    mgr->SetThreadName(0xffffffff, name.ToNarrow().c_str());
    for (;;)
    {
        Task *waiter = mgr->GetNextTask(threadIndex);
        if (mgr->IsShuttingDown())
        {
            if (waiter == 0)
            {
                if (isFirstThread == true)
                {
                    waitingForFinalTask = true;
                    Task *p;
                    do
                    {
                        p = mgr->GetNextTask(threadIndex);
                    } while (p == 0);
                    p->Execute(100.0f);
                }
                finishSignaled = true;
                return 0;
            }
        }
        if (waiter != 0)
        {
            if (waiter->Execute(1.0f / 60.0f) == 2)
            {
                ECResMan::ReadRequest *task = waiter->statusTask;
                ThreadManager::Get()->QueueTask(waiter, task);
            }
        }
    }
}
