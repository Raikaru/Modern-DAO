#pragma once

#include "Multithreading/TaskDeque.h"
#include <map>
#include "Multithreading/Mutex.h"
#include "Multithreading/Semaphore.h"

namespace Multithreading
{
class Task;

typedef std::map<unsigned int, TaskDeque, std::greater<unsigned int> > PriorityQueues;

class TaskPriorityMap : public PriorityQueues
{
  public:
    bool IsEmpty();
    Task *PopFront();
    bool Remove(Task *&);
    Task *&Front();
    static Task *s_nullTask;
};

class TaskQueue
{
  public:
    TaskQueue();
    ~TaskQueue();
    Mutex mutex;            // +0x00
    Semaphore sem;          // +0x20
    TaskPriorityMap queues; // +0x24
};
} // namespace Multithreading
