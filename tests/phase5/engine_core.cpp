// Compile the game's own source files, with no game libraries or SDKs.
#include "Multithreading/AtomicInt.h"
#include "Multithreading/Event.h"
#include "Multithreading/Mutex.h"
#include "Multithreading/Semaphore.h"
#include "Renderer/GraphicsCommandRing.h"
#include <array>
#include <cstdlib>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <thread>
#include <vector>

#define EXPECT(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (false)

static void taskWorkers()
{
    using namespace Multithreading;
    constexpr unsigned tasks = 4096;
    constexpr unsigned workers = 4;
    std::array<unsigned, workers> counts{};
    std::array<unsigned, workers> sums{};
    std::vector<std::thread> work;
    AtomicInt pending;
    pending.Exchange(tasks - 1);
    Semaphore start(0, workers);
    EXPECT(!start.Wait(0));
    for (unsigned n = 0; n < workers; ++n)
    {
        work.emplace_back([&, n] {
            EXPECT(start.Wait(5000));
            for (int i = pending.PostDecrement(); i >= 0; i = pending.PostDecrement())
            {
                ++counts[n];
                sums[n] += static_cast<unsigned>(i);
            }
        });
    }
    EXPECT(start.Release(workers));
    for (auto &thread : work)
        thread.join();

    unsigned sum = 0, count = 0;
    for (unsigned n = 0; n < workers; ++n)
    {
        sum += sums[n];
        count += counts[n];
    }
    EXPECT(count == tasks && sum == tasks * (tasks - 1) / 2);
    EXPECT(pending.Get() == -1 - static_cast<int>(workers));
    pending.Exchange(-1);
    EXPECT(pending.PostDecrement() == -1 && pending.Get() == -2);
}

static void hostWrappers()
{
    using namespace Multithreading;
    Mutex recursive(true, 0), plain(false, 0);
    EXPECT(recursive.Lock(-1) && recursive.Lock(0));
    EXPECT(recursive.Unlock() && recursive.Unlock());
    EXPECT(plain.Lock(-1) && !plain.Lock(0));
    bool acquired = false;
    std::thread observer([&] {
        acquired = plain.Lock(0);
        if (acquired)
            plain.Unlock();
    });
    observer.join();
    EXPECT(!acquired && plain.Unlock());
    Event single(1, 0), manual(0, 1);
    EXPECT(single.Wait(0) && !single.Wait(0));
    EXPECT(single.Set() && single.Set() && single.Wait(0) && !single.Wait(0));
    EXPECT(!manual.Wait(0) && manual.Set() && manual.Wait(0) && manual.Wait(0));
    EXPECT(manual.Reset() && !manual.Wait(0));
}

#ifdef DAO_LINUX_ENGINE
static void drawBindings(Renderer::GraphicsCommandRing &ring)
{
    using Scope = Renderer::GraphicsCommandRing::BindingScope;
    auto &state = ring.bindings;
    int a{}, b{};
    EXPECT(!state.pixel(&a) && !state.pixel(&a));
    {
        Scope stage(&ring);
        EXPECT(!state.texture(15, nullptr) && state.texture(15, nullptr));
        EXPECT(!state.texture(15, &a) && !state.texture(14, &a));
        EXPECT(!state.texture(16, &a) && !state.texture(16, &a));
        EXPECT(!state.texture(-1, &a));
        EXPECT(!state.vertex(&a) && !state.pixel(&a));
        EXPECT(state.vertex(&a) && state.pixel(&a));
        ring.StageState();
        ring.PublishDraw();
        EXPECT(ring.Pending() == 2);
        ring.Retire(2);
        EXPECT(state.texture(15, &a) && !state.texture(15, &b));
        EXPECT(!state.texture(15, &a) && state.texture(14, &a));
        EXPECT(!state.vertex(nullptr) && state.pixel(&a));
        // An arbitrary command can modify the device state, or destroy
        // and recreate a resource at exactly the same address.
        ring.Publish();
        ring.Retire();
        EXPECT(!state.texture(14, &a) && !state.pixel(&a));
    }
    {
        Scope outer(&ring);
        EXPECT(!state.pixel(&a) && state.pixel(&a));
        {
            Scope inner(&ring);
            EXPECT(!state.pixel(&a) && state.pixel(&a));
        }
        EXPECT(!state.pixel(&a) && !state.pixel(&a));
    }
    {
        Scope stage(&ring);
        EXPECT(!state.texture(0, &b) && state.texture(0, &b));
        ring.FlushState(); // A drain with no pending packets still invalidates.
        EXPECT(!state.texture(0, &b));
    }
    EXPECT(!state.texture(0, &b) && ring.Pending() == 0);
    ring.reuseBindings = false;
    {
        Scope disabled(&ring);
        EXPECT(!state.texture(0, &a) && !state.texture(0, &a));
        EXPECT(!state.vertex(&b) && !state.vertex(&b));
        EXPECT(!state.pixel(&b) && !state.pixel(&b));
    }
    ring.reuseBindings = true;
}
#endif

static void commandQueue()
{
    // One writer and one reader exchange distinct command payloads. Publishing
    // and retiring the count are the only synchronization between them.
    std::unique_ptr<Renderer::GraphicsCommandRing> ring(new Renderer::GraphicsCommandRing);
    EXPECT(ring->Pending() == 0);
#ifdef DAO_LINUX_ENGINE
    drawBindings(*ring);
#endif
    ring->writeCursor = ring->commandBuffer;
    ring->readCursor = ring->commandBuffer;
    constexpr int commands = 16384;
    std::thread consumer([&] {
        for (int i = 0; i < commands; ++i)
        {
            while (ring->Pending() == 0)
                std::this_thread::yield();
            EXPECT(*ring->readCursor++ == static_cast<unsigned>(i));
            ring->Retire();
        }
    });
    for (int i = 0; i < commands; ++i)
    {
        ring->PushInt(i);
        ring->Publish();
    }
    consumer.join();
    EXPECT(ring->Pending() == 0 && ring->readCursor == ring->writeCursor);

#ifdef DAO_LINUX_ENGINE
    // Cross a counter wrap, drain, and reuse the same storage while the
    // consumer is still live. A retired command must no longer touch it.
    ring->published = ring->retired = UINT64_MAX - 8;
    constexpr unsigned batches = 1000, batchSize = 33;
    std::thread reader([&] {
        unsigned received = 0;
        while (received < batches * batchSize)
        {
            int pending = ring->Pending();
            if (!pending)
                ring->WaitForWork();
            EXPECT(pending >= 0 && pending <= int(batchSize));
            for (int j = 0; j < pending; ++j)
            {
                EXPECT(ring->ReadValue<unsigned>() == received);
                EXPECT(ring->ReadValue<unsigned>() == ~received);
                ++received;
            }
            if (pending)
                ring->Retire(pending);
            ring->NotifyDrained();
        }
    });
    for (unsigned batch = 0; batch < batches; ++batch)
    {
        ring->writeCursor = ring->readCursor = ring->commandBuffer;
        for (unsigned j = 0; j < batchSize; ++j)
        {
            auto value = batch * batchSize + j;
            ring->PushInt(value);
            ring->PushInt(~value);
            if (j % 7 == 6)
                ring->Publish();
            else
                ring->StageState();
        }
        // The final partial group must be visible even without a draw.
        ring->FlushState();
        ring->FlushState();
        while (ring->Pending())
            ring->WaitForDrain();
        EXPECT(ring->readCursor == ring->writeCursor);
    }
    reader.join();
#endif

    // A screenshot command contains two pointers, seven arguments and a
    // fixed-size native path. A following command must still be readable.
    using Ring = Renderer::GraphicsCommandRing;
    // A mixed packet starts with a 32-bit opcode, immediately followed
    // by a native pointer. Compare the byte count and every field.
    auto *packet = ring->readCursor;
    ring->PushFields(Renderer::CmdSetTexture, ring.get(), 13, -0.5f);
    EXPECT(static_cast<char *>(ring->writeCursor) - reinterpret_cast<char *>(packet) == Ring::CommandBytes(3, 1));
    EXPECT(ring->ReadValue<int>() == Renderer::CmdSetTexture);
    EXPECT(ring->ReadValue<Ring *>() == ring.get());
    EXPECT(ring->ReadValue<int>() == 13 && ring->ReadValue<float>() == -0.5f);
    EXPECT(ring->readCursor == ring->writeCursor);
    static_assert(sizeof(Ring::CapturePath) == 512 * sizeof(wchar_t), "capture path width");
    auto *start = ring->readCursor;
    ring->PushInt(Renderer::CmdSaveToFile);
    ring->PushPtr(ring.get());
    ring->PushPath(L"screen.dds");
    for (int i = 0; i < 6; ++i)
        ring->PushInt(i);
    ring->PushPtr(nullptr);
    ring->PushInt(1);
    EXPECT(static_cast<char *>(ring->writeCursor) - reinterpret_cast<char *>(start) ==
           Ring::CommandBytes(8, 2, sizeof(Ring::CapturePath)));
    ring->PushInt(Renderer::CmdPresent);
    EXPECT(ring->ReadValue<unsigned>() == Renderer::CmdSaveToFile);
    EXPECT(ring->ReadValue<const void *>() == ring.get());
    Ring::CapturePath path;
    memcpy(path, ring->readCursor, sizeof(path));
    ring->readCursor += sizeof(path) / 4;
    EXPECT(std::wcscmp(path, L"screen.dds") == 0 && path[511] == 0);
    for (int i = 0; i < 6; ++i)
        EXPECT(ring->ReadValue<int>() == i);
    EXPECT(ring->ReadValue<const void *>() == nullptr);
    EXPECT(ring->ReadValue<int>() == 1);
    EXPECT(ring->ReadValue<unsigned>() == Renderer::CmdPresent);
    EXPECT(ring->readCursor == ring->writeCursor);

    // The consumer rounds shader payload lengths up to whole words.
    ring->PushBytes("abc", 3);
    ring->PushFloat(2.5f);
    EXPECT(!memcmp(ring->readCursor, "abc", 3));
    ring->readCursor += Ring::Padded(3) / 4;
    EXPECT(ring->ReadValue<float>() == 2.5f);
    EXPECT(ring->readCursor == ring->writeCursor);
}

int main()
{
    taskWorkers();
    hostWrappers();
    commandQueue();
    std::puts("Engine counters, events, locks, semaphore and render command queue passed.");
}
