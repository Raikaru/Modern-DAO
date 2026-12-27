#pragma once
#include "Port/Sync.h"
#include "Port/Threads.h"
#include <atomic>
#include <thread>

// Exercise the exact same counting and scheduling contract on both providers.
static bool syncContract()
{
    namespace sync = dao::port::sync;
    EXPECT(dao::port::threads::availableProcessors() >= 1);
    EXPECT(!sync::createSemaphore(-1, 2));
    EXPECT(!sync::createSemaphore(3, 2));
    EXPECT(!sync::createSemaphore(0, 0));
    auto sem = sync::createSemaphore(1, 2);
    EXPECT(sem && !sync::release(sem, 0) && !sync::release(sem, -1));
    EXPECT(!sync::release(sem, 2));
    EXPECT(sync::acquire(sem, 0) && !sync::acquire(sem, 0));
    EXPECT(!sync::acquire(sem, 1));
    std::atomic<unsigned> count{0};
    auto worker = [&] { if (sync::acquire(sem, 4000)) ++count; };
    std::thread a(worker), b(worker);
    const bool released = sync::release(sem, 2);
    a.join();
    b.join();
    EXPECT(released && count == 2 && !sync::acquire(sem, 0));
    EXPECT(sync::release(sem, 1) && sync::acquire(sem, 0xffffffffu));
    sync::closeSemaphore(sem);
    return true;
}
