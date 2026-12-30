#include "Port/ActiveSlots.h"
#include "Port/SceneBatch.h"
#include "Port/SceneObjects.h"
#include "Port/TrackPresence.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d failed %s\n", __LINE__, #condition); std::abort(); } } while (false)

using dao::port::ActiveSlots;
using dao::port::SceneBatch;

static void trackPresence()
{
    struct Cursor
    {
        const int *keys = nullptr;
        unsigned short key = 0;
        bool hasBoundKey = false;
    };
    const int source = 0;
    constexpr unsigned columns = 137;
    std::vector<Cursor> table;
    dao::port::refreshTrackPresence(table.data(), 0, columns);
    for (unsigned rows = 1; rows <= 9; ++rows)
    {
        table.resize(rows * columns);
        for (unsigned turn = 0; turn <= rows; ++turn)
        {
            const unsigned changed = rows - 1 - turn % rows;
            for (unsigned i = 0; i < columns; ++i)
                table[changed * columns + i].keys = turn != rows && (i + turn) % 7 == 0 ? &source : nullptr;
            dao::port::refreshTrackPresence(table.data(), rows, columns);
            for (unsigned i = 0; i < columns; ++i)
            {
                bool any = false;
                for (unsigned j = i; j < table.size(); j += columns)
                {
                    ++table[j].key;
                    any |= table[j].keys != nullptr;
                }
                CHECK(table[i].hasBoundKey == any);
            }
        }
    }
}

static void sceneObjects()
{
    using List = ECBase::ECList<int *>;
    dao::port::SceneObjects<int *> scene(nullptr);
    std::array<int, 1024> models{};
    auto &list = scene.traversal();
    std::vector<int *> expected;
    auto verify = [&] {
        CHECK(scene.empty() == expected.empty());
        CHECK(std::equal(list.begin(), list.end(), expected.begin(), expected.end()));
        std::size_t i = 0;
        scene.each([&](int *object) { CHECK(i < expected.size() && object == expected[i++]); });
        CHECK(i == expected.size());
    };
    auto add = [&](int *object) {
        scene.push_back(object);
        expected.push_back(object);
    };
    auto remove = [&](int *object) {
        CHECK(scene.Contains(&object) == list.Contains(&object));
        scene.ListRemoveValue(&object);
        expected.erase(std::remove(expected.begin(), expected.end(), object), expected.end());
        CHECK(!scene.Contains(&object) && !list.Contains(&object));
    };

    verify();
    remove(&models[0]);
    add(&models[0]);
    add(&models[1]);
    add(&models[2]);
    List::Cursor cursor;
    CHECK(*list.GetFirst(&cursor) == &models[0]);
    CHECK(*list.GetNext_0xC(&cursor) == &models[1]);
    // Removing the first model must leave a cursor on the second intact,
    // even across duplicate insertions and growth of the contiguous index.
    for (auto &model : models)
        add(&model);
    remove(&models[0]);
    remove(&models.back());
    CHECK(*cursor.first == &models[1]);
    CHECK(*list.GetNext_0xC(&cursor) == &models[2]);
    verify();

    unsigned seed = 17;
    for (unsigned i = 0; i < 4096; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        auto *model = &models[seed % models.size()];
        if (seed >> 31)
            add(model);
        else
            remove(model);
        if (i % 37 == 0)
            verify();
        if (i == 2048)
        {
            scene.Clear();
            expected.clear();
            verify();
        }
    }
    verify();
}

static void activity()
{
    ActiveSlots slots;
    constexpr size_t n = 1025;
    slots.reserve(n);
    std::array<bool, n> live{};
    unsigned seed = 98;
    for (unsigned r = 0; r < 1200; ++r)
    {
        for (unsigned j = 0; j < 37; ++j)
        {
            seed = seed * 1664525u + 1013904223u;
            const auto k = seed % n;
            live[k] = (seed >> 8) & 1;
            slots.set(k, live[k]);
        }
        std::vector<size_t> readOnly;
        slots.each([&](size_t i) { readOnly.push_back(i); });
        std::size_t index = 0;
        for (auto i = slots.next(); i < n; i = slots.next(i + 1))
        {
            CHECK(live[i] && index < readOnly.size() && readOnly[index++] == i);
            if ((i + r) % 8 == 0)
            {
                slots.set(i, false);
                live[i] = false;
            }
        }
        CHECK(index == readOnly.size());
        for (std::size_t i = 0; i < n; ++i)
            CHECK((slots.next(i) == i) == live[i]);
    }
    ActiveSlots events;
    events.set(63);
    events.set(90);
    std::vector<std::size_t> visited;
    for (auto i = events.next(); i < n; i = events.next(i + 1))
    {
        visited.push_back(i);
        if (i == 63)
        {
            events.set(2);   // Earlier clips wait until the next pass.
            events.set(64);  // Later clips are still eligible on this pass.
            events.set(90, false);
            events.set(999);
        }
    }
    CHECK(visited == (std::vector<std::size_t>{63, 64, 999}));
    CHECK(events.next() == 2);
}

static void batches()
{
    CHECK(SceneBatch::helpers(1024, 0) == 0);
    CHECK(SceneBatch::helpers(1024, 2) == 0);
    CHECK(SceneBatch::helpers(23, 32) == 0);
    CHECK(SceneBatch::helpers(24, 3) == 1);
    CHECK(SceneBatch::helpers(96, 8) == 4);
    SceneBatch batch;
    for (unsigned r = 0; r < 40; ++r)
    {
        for (unsigned length : {0u, 1u, 23u, 24u, 25u, 47u, 97u, 332u, 1025u})
        {
            const unsigned processors = r % 10;
            std::array<std::atomic<unsigned>, 1025> calls;
            for (auto &x : calls) x.store(0);
            std::array<unsigned, 1025> values{};
            unsigned tickets = 0;
            unsigned queued = 0;
            std::vector<std::thread> pool;
            auto run = [&](unsigned i) {
                CHECK(i < length && calls[i].fetch_add(1) == 0);
                if (i % 7 == 0) std::this_thread::yield();
                values[i] = i + 37;
            };
            auto launch = [&] {
                ++tickets;
                switch ((tickets + r) % 3)
                {
                case 0: ++queued; break;                    // Busy pool
                case 1: batch.help(run); break;             // Disabled queue
                case 2: pool.emplace_back([&] { batch.help(run); }); break;
                }
            };
            batch.submit(length, processors, run, launch);
            CHECK(tickets == SceneBatch::helpers(length, processors));
            auto withdraw = [&] {
                if (!queued) return false;
                --queued;
                return true;
            };
            batch.join(run, withdraw);
            batch.join(run, withdraw);
            CHECK(queued == 0);
            for (unsigned i = 0; i < length; ++i)
                CHECK(calls[i].load() == 1 && values[i] == i + 37);
            for (auto &t : pool) t.join();
        }
    }
}

// A claimed helper can be delayed between dequeue and execution. Joining
// must wait for its ticket even after the submitter has run every item.
static void lateHelper()
{
    SceneBatch batch;
    std::thread worker;
    std::atomic<bool> release{false};
    unsigned calls = 0;
    bool started = false;
    auto post = [&] {
        CHECK(!started);
        started = true;
        worker = std::thread([&] {
            while (!release.load()) std::this_thread::yield();
            batch.help([](unsigned) { CHECK(false); });
        });
    };
    auto run = [&](unsigned) { ++calls; };
    batch.submit(24, 3, run, post);
    batch.join(run, [&] {
        CHECK(calls == 24);
        release = true;
        return false;
    });
    CHECK(release && started);
    worker.join();
}

int main()
{
    trackPresence();
    sceneObjects();
    activity();
    batches();
    lateHelper();
    std::puts("Scene object ordering, active slots and scene batch completion passed");
}
