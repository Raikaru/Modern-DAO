#include "PCH/CorePCH.h"
#include "Multithreading/TaskGroup.h"
#include "Multithreading/ThreadManager.h"
#include "Multithreading/TaskQueue.h"
#include "Multithreading/Thread.h"
#include "Port/Time.h"
#include "Port/Threads.h"

// FUNCTION: 0x004D7E30
inline const wchar_t *Multithreading::TaskGroup::GetName()
{
    return L"TaskGroup";
}

#ifdef DAO_LINUX_ENGINE
// Animation and emitter groups are joined by the submitting scene thread.
// Each queued copy uses the normal one-stage Task::RemoveFromQueue. Helpers
// claim work from the batch, without a queue round trip for each object.
Multithreading::TaskGroup::TaskGroup() : Task(0), tasks(0)
{
}

Multithreading::TaskGroup::~TaskGroup()
{
    Wait();
}

void Multithreading::TaskGroup::Submit()
{
    auto *manager = ThreadManager::Get();
    if (manager->IsShuttingDown())
        return;
    static const unsigned processors = ::dao::port::threads::availableProcessors();
    batch.submit(tasks.size(), processors, [this](unsigned i) { tasks[i]->Execute(1.0f); },
                 [this, manager] { manager->QueueTask(this, nullptr); });
}

void Multithreading::TaskGroup::Wait()
{
    batch.join([this](unsigned i) { tasks[i]->Execute(1.0f); }, [this] {
        auto *manager = ThreadManager::Get();
        return manager && manager->RemoveTask(this);
    });
}

int Multithreading::TaskGroup::Execute(float)
{
    batch.help([this](unsigned i) { tasks[i]->Execute(1.0f); });
    return 3;
}

void Multithreading::TaskGroup::RunInline()
{
    Execute(0.0f);
}
#else
extern Multithreading::ThreadManager *g_threadManager;

// FUNCTION: 0x004D7C40
void Multithreading::TaskGroup::RunNextTask()
{
    int idx = nextTaskIndex.PostDecrement();
    if (idx >= 0)
    {
        Task *&t = tasks[idx];
        t->Execute(1.0f);
        outstandingTaskCount.PostDecrement();
    }
    else
    {
        nextTaskIndex.Exchange(-1);
    }
}

// FUNCTION: 0x004D7CA0
void Multithreading::TaskGroup::RunInline()
{
    do
    {
        RunNextTask();
    } while (nextTaskIndex.Get() >= 0);
    removedFromQueue = true;
    queueRemovalAcknowledged = true;
}

// FUNCTION: 0x004D7CD0
void Multithreading::TaskGroup::Wait()
{
    do
    {
        RunNextTask();
    } while (nextTaskIndex.Get() >= 0);
    if (this->queueRemovalAcknowledged == 0)
    {
        do
        {
            Multithreading::YieldCurrentThread();
        } while (this->queueRemovalAcknowledged == 0);
    }
    ::dao::port::Tick start = ::dao::port::Time::ticks();
    int v = outstandingTaskCount.Get();
    while (v > 0 && ::dao::port::Time::ticks() - start <= 0x3e8)
    {
        Multithreading::YieldCurrentThread();
        v = outstandingTaskCount.Get();
    }
}

// FUNCTION: 0x004D7D40
int Multithreading::TaskGroup::Execute(float dt)
{
    RunNextTask();
    if (this->removedFromQueue != 0)
    {
        this->queueRemovalAcknowledged = 1;
    }
    return 3;
}

// FUNCTION: 0x004D7D60
void Multithreading::TaskGroup::Begin()
{
    if (!ThreadManager::Get()->IsShuttingDown())
    {
        nextTaskIndex.Exchange(tasks.size() - 1);
        outstandingTaskCount.Exchange(tasks.size());
    }
}

void Multithreading::TaskGroup::Submit()
{
    Begin();
    if (GetStageCount() <= 0)
        return;
    removedFromQueue = false;
    queueRemovalAcknowledged = false;
    ThreadManager::Get()->QueueTask(this, 0);
}

// FUNCTION: 0x004D7DC0
Multithreading::TaskGroup::~TaskGroup()
{
    if (g_threadManager != 0)
        ThreadManager::Get()->RemoveTask(this);
}

// Folded with Renderer::FrameBufferEffect::GetStageCount (0x0045F4E0).
int Multithreading::TaskGroup::GetStageCount()
{
    Task **first = tasks.RawFirst();
    if (first == 0)
    {
        return 0;
    }
    return (tasks.RawLast() - first);
}

// FUNCTION: 0x004D7E60
inline Multithreading::Task *Multithreading::TaskGroup::RemoveFromQueue(TaskQueue *queue)
{
    if (nextTaskIndex.Get() < 0)
    {
        if (queue->queues.Front() == this)
        {
            queue->queues.PopFront();
            removedFromQueue = true;
        }
    }
    return this;
}

// FUNCTION: 0x004D7EA0
Multithreading::TaskGroup::TaskGroup() : Task(0), tasks(0)
{
    nextTaskIndex.Exchange(-1);
    removedFromQueue = true;
    queueRemovalAcknowledged = true;
}
#endif
