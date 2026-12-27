#include "Port/Adapter.h"
#include "Port/Application.h"
#include "Port/Audio.h"
#include "Port/Files.h"
#include "Port/Locations.h"
#include "Port/Movie.h"
#include "Port/Network.h"
#include "Port/Settings.h"
#include "Port/Simulation.h"
#include "Port/Timing.h"
#include "Port/UpdateService.h"
#include "Port/Vegetation.h"
#include "Port/Visibility.h"
#include "Port/Window.h"
#define DAO_SYNC_PROVIDER_HEADER "Port/Providers/StandardSync.h"
#define DAO_THREAD_PROVIDER_HEADER "Port/Providers/StandardThreads.h"
#include "Port/Sync.h"
#include "Port/Threads.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

#define EXPECT(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (false)

using namespace dao::port;

struct Host final : Application
{
    bool allow = false;
    int runs = 0, quits = 0;
    bool launch(const wchar_t *, const wchar_t *) override { ++runs; return allow; }
    void requestQuit() override { ++quits; }
    void warning(const wchar_t *, const wchar_t *) override {}
    bool openWebPage(const wchar_t *url) override { return webAddress(url); }
};

static void networkTests()
{
    static_assert(sizeof(network::Socket) == sizeof(void *), "Socket must retain a native handle");
    static_assert(sizeof(network::Address) == 4, "IPv4 address width");
    network::Endpoint ep{};
    const unsigned char loopback[] = {127, 0, 0, 1};
    EXPECT(network::parseEndpoint("127.0.0.1:1234", ep));
    EXPECT(std::memcmp(&ep.address, loopback, sizeof(loopback)) == 0 && ep.port == 1234);
    EXPECT(network::parseEndpoint("0.0.0.0:0", ep) && ep.port == 0 && ep.address == 0);
    EXPECT(network::parseEndpoint("255.255.255.255:65535", ep));
    EXPECT(ep.address == 0xffffffffu && ep.port == 65535);
    const char *invalid[] = {nullptr, "", "1.2.3:4", "1.2.3.4", "1.2.3.4:",
        "256.1.2.3:4", "1..2.3:4", "1.2.3.-4:5", "1.2.3.4:65536", "1.2.3.4:5!",
        "1.2.3.4:99999999999999999999999"};
    for (const char *text : invalid)
    {
        EXPECT(!network::parseEndpoint(text, ep));
        EXPECT(ep.address == 0xffffffffu && ep.port == 65535);
    }
}

static void hostTests()
{
    EXPECT(paths::parentDirectory(L"C:\\test.exe") == L"C:\\");
    EXPECT(paths::parentDirectory(L"C:\\program files\\app.exe") == L"C:\\program files");
    EXPECT(paths::parentDirectory(L"/app") == L"/");
    EXPECT(paths::parentDirectory(L"app").empty());
    EXPECT(paths::parentDirectory(L"").empty());
    Host host;
    EXPECT(host.openWebPage(L"https://example.org/help?language=fr"));
    EXPECT(host.openWebPage(L"HTTP://example.org/"));
    EXPECT(!host.openWebPage(nullptr) && !host.openWebPage(L"http"));
    EXPECT(!host.openWebPage(L"file:///http.txt") && !host.openWebPage(L"https://"));
    EXPECT(!host.openWebPage(L"c:\\http\\file") && !host.openWebPage(L"http://bad space"));
    EXPECT(!launch(host, L"", L"", true) && host.runs == 0);
    EXPECT(!launch(host, L"app", L"args", true) && host.quits == 0);
    host.allow = true;
    EXPECT(launch(host, L"app", L"", false) && host.quits == 0);
    EXPECT(launch(host, L"app", L"args", true) && host.quits == 1);
    EXPECT(elapsed(4u, 0xfffffffdu) == 7u);
    const auto start = SteadyTime::microseconds();
    SteadyTime::delay(0);
    EXPECT(SteadyTime::microseconds() >= start);
    EXPECT(files::bytes(0, 0xffffffffu) == 0);
    EXPECT(files::bytes(1, 0xffffffffu) == 0xffffffffu);
    EXPECT(files::bytes(3, 0x60000000u) == 0);
    EXPECT(files::bytes(4, 1024) == 4096);
    EXPECT(files::offset(-1, -1) == -1);
    EXPECT(files::offset(-1, 0) == 4294967295LL);
    EXPECT(files::offset(1, 1) == 4294967297LL);
    EXPECT(files::offset(0, -1) == -4294967296LL);
}

struct FakeTime
{
    static Tick now;
    static Tick ticks() { return now; }
    static void delay(Tick ms) { now += ms; }
};
Tick FakeTime::now = 0;

struct UpdateProbe final : updater::Service
{
    std::vector<updater::Status> states;
    unsigned index = 0, starts = 0;
    bool managerOk = true, canOpen = true, canStart = true;
    bool manager() override { return managerOk; }
    bool open() override { return canOpen; }
    bool start() override { ++starts; return canStart; }
    unsigned error() const override { return 99; }
    bool query(updater::Status &status) override
    {
        if (index == states.size())
            return false;
        status = states[index++];
        return true;
    }
};

static void updaterTests()
{
    using namespace dao::port::updater;
    EXPECT(pollInterval(0) == 1000 && pollInterval(55550) == 5555 && pollInterval(500000) == 10000);
    const Status stopped{State::Stopped};
    const Status stopping{State::Stopping, 3, 0, 1, 1800};
    const Status starting{State::Starting, 2, 0, 1, 1800};
    const Status next{State::Starting, 2, 0, 2, 1800};
    const Status running{State::Running};
    UpdateProbe service;
    auto result = [&] { return ensureRunning<FakeTime>(service); };
    service.managerOk = false;
    EXPECT(result().outcome == Outcome::ManagerFailed);
    service.managerOk = true;
    service.canOpen = false;
    EXPECT(result().outcome == Outcome::OpenFailed);
    service.canOpen = true;
    EXPECT(result().outcome == Outcome::QueryFailed && result().error == 99);
    service.states = {running};
    EXPECT(result().outcome == Outcome::AlreadyActive && service.starts == 0);
    service = UpdateProbe{};
    service.states = {stopping, stopped, starting, next, next, running};
    FakeTime::now = 0xffffff00u;
    EXPECT(result().outcome == Outcome::Started && service.starts == 1);
    EXPECT(elapsed(FakeTime::now, 0xffffff00u) == 4000);
    service = UpdateProbe{};
    service.states = {stopping, stopping, stopping, running};
    EXPECT(result().outcome == Outcome::StopTimeout && !service.starts);
    service = UpdateProbe{};
    service.states = {stopped, starting, starting, starting, running};
    FakeTime::now = 0xffffff00u;
    EXPECT(result().outcome == Outcome::StartTimeout && service.starts == 1);
    service = UpdateProbe{};
    service.states = {stopped};
    service.canStart = false;
    EXPECT(result().outcome == Outcome::StartFailed);
    service = UpdateProbe{};
    service.states = {stopped, stopped};
    EXPECT(result().outcome == Outcome::UnexpectedState);
}

static void windowTests()
{
    using namespace dao::port::window;
    using dao::port::adapter::memoryMiB;
    constexpr std::uint64_t mib = 1024 * 1024;
    static_assert(memoryMiB(0) == 0 && memoryMiB(1) == 8, "missing and tiny adapters");
    static_assert(memoryMiB(16 * mib) == 16 && memoryMiB(16 * mib + 1) == 32, "small memory step");
    static_assert(memoryMiB(64 * mib) == 64 && memoryMiB(64 * mib + 1) == 128, "large memory step");
    static_assert(memoryMiB(0xfffffff0u) == 4096 && memoryMiB(8 * 1024 * mib) == 8192, "wide arithmetic");
    EXPECT(aspectRatio({1920, 1080, false}, 1280, 720) == 1.0f);
    EXPECT(std::fabs(aspectRatio({1920, 1080, false}, 1024, 768) - 4.f/3.f) < 1e-6f);
    EXPECT(std::fabs(aspectRatio({1920, 1080, true}, 1024, 768) - .75f) < 1e-6f);
    EXPECT(aspectRatio({1920, 1080, true}, 0, 0) == 1.0f && aspectRatio({}, 640, 480) == 1.0f);
    constexpr Bounds area{10, 50, 1930, 1130};
    constexpr auto p = centered(area, 1280, 720);
    static_assert(p.x == 330 && p.y == 230, "window center");
    constexpr auto outer = Bounds{-20, 40, 800, 680};
    constexpr auto inner = clientOnScreen(outer, {0, 0, 800, 600});
    static_assert(inner.left == -10 && inner.right == 790 && inner.top == 70 && inner.bottom == 670,
                  "title bar and borders");
    constexpr auto held = pixel(inner, {11, 12});
    EXPECT(held.width() == 1 && held.height() == 1 && held.left == 1 && held.top == 82);
    EXPECT(edge(-2, 10) == -1 && edge(0, 10) == -1 && edge(2, 10) == 0);
    EXPECT(edge(9, 10) == 1 && edge(10, 10) == 1);
}

static void eventTests()
{
    Signal once(false, false);
    EXPECT(!once.wait(0));
    once.set();
    once.set();
    EXPECT(once.wait(0));
    EXPECT(!once.wait(0));
    Signal manual(true, true);
    EXPECT(manual.wait(0) && manual.wait(0));
    manual.reset();
    EXPECT(!manual.wait(1));
    std::atomic<int> passed{0};
    std::thread waiter([&] { if (manual.wait(2000)) ++passed; });
    manual.set();
    waiter.join();
    EXPECT(passed == 1 && manual.wait(0));
    dao::port::sync::Section critical;
    dao::port::sync::initialize(critical);
    EXPECT(dao::port::sync::enter(critical, false));
    EXPECT(dao::port::sync::enter(critical, true));
    std::thread contending([&] {
        const bool acquired = dao::port::sync::enter(critical, false);
        if (acquired)
            dao::port::sync::leave(critical);
        EXPECT(!acquired);
    });
    contending.join();
    dao::port::sync::leave(critical);
    dao::port::sync::leave(critical);
    dao::port::sync::destroy(critical);
}

struct Work
{
    threads::Id observed = 0;
    std::atomic<int> runs{0};
    Signal release{true, false};
};

static int runWorker(void *arg)
{
    auto &job = *static_cast<Work *>(arg);
    job.observed = threads::current();
    ++job.runs;
    job.release.wait(2000);
    return 0;
}

static void threadTests()
{
    const auto main = threads::current();
    EXPECT(main && main != 0xffffffffu && main == threads::current());
    EXPECT(!threads::resume(nullptr) && !threads::wait(nullptr, 0));
    threads::close(nullptr);

    for (bool suspended : {true, false})
    {
        Work job;
        threads::Id id{};
        const auto handle = threads::start<runWorker>(&job, suspended, id);
        EXPECT(handle && id && id != main && !threads::wait(handle, 0));
        if (suspended)
            EXPECT(job.runs == 0);
        EXPECT(threads::resume(handle) && threads::resume(handle));
        job.release.set();
        EXPECT(threads::wait(handle, 5000) && threads::wait(handle, 0));
        EXPECT(job.runs == 1 && job.observed == id);
        threads::close(handle);
    }

    Work pending;
    threads::Id id{};
    const auto cancelled = threads::start<runWorker>(&pending, true, id);
    EXPECT(cancelled && id);
    threads::close(cancelled);
    EXPECT(pending.runs == 0);
}

struct Film final : movie::Stream
{
    movie::Info metadata{{1280, 720}, 120, 30, 1};
    unsigned current = 1, nextKey = 90, delayFrames = 0, restarts = 0, decodes = 0, sought = 0;
    bool delayed = false, usable = true;
    movie::Info info() const override { return metadata; }
    unsigned frame() const override { return current; }
    void setVolume(int) override {}
    void pause(bool) override {}
    bool prepare() override { return usable = true; }
    void discard() override { usable = false; }
    bool ready() const override { return usable; }
    void restorePosition() override {}
    bool waiting() override { return delayed; }
    void decode() override { ++decodes; current += delayFrames; }
    unsigned keyAfter(unsigned index) override { sought = index; return nextKey; }
    void restart() override { ++restarts; current = 1; }
    void seek(unsigned index) override { current = index; }
    void next() override { ++current; }
    void draw(Graphics::GraphicsDriver &, const movie::Placement &) override {}
};

static void movieTests()
{
    using namespace dao::port::movie;
    Film film;
    EXPECT(film.info().duration() == 4.0f);
    auto fit = layout({1280, 800}, film.info().pixels, false);
    auto crop = layout({1280, 800}, film.info().pixels, true);
    EXPECT(std::abs(fit.y - 40) < 0.001f && fit.x == 0);
    EXPECT(crop.x < 0 && crop.y == 0);
    auto pillar = layout({1920, 1080}, {640, 480}, false);
    EXPECT(std::abs(pillar.x - 240) < 0.001f && pillar.y == 0);
    EXPECT(layout({0, 0}, {0, 0}, true).scaleX == 1);
    film.delayed = true;
    EXPECT(advance(film, false, false, 4, 2) == Result::Waiting && film.decodes == 0);
    EXPECT(advance(film, true, false, 4, 2) == Result::Playing && film.current == 2);
    EXPECT(film.sought == 0);
    film.delayed = false;
    film.delayFrames = 3;
    EXPECT(advance(film, false, false, 4, 2) == Result::Playing);
    EXPECT(film.sought == 63 && film.current == 90);
    film.delayFrames = 0;
    film.nextKey = 0;
    EXPECT(advance(film, false, false, 4, 3.5f) == Result::Playing && film.current == 91);
    film.current = 120;
    EXPECT(advance(film, false, false, 4, 0) == Result::Finished && film.current == 120);
    EXPECT(advance(film, false, true, 4, 0) == Result::Playing && film.restarts == 1 && film.current == 1);
    film.discard();
    EXPECT(advance(film, false, false, -1, 0) == Result::Unavailable);
    EXPECT(film.prepare());
    EXPECT(skipCount(film.info(), 1, -1, 100) == 0);
    EXPECT(skipCount(film.info(), 1, 2, -2) == 0);
    EXPECT(skipCount(film.info(), 1, 2, std::numeric_limits<float>::infinity()) == 0);
    film.metadata.divisor = 0;
    EXPECT(film.info().duration() < 0 && advance(film, false, true, 1, 0) == Result::Unavailable);
}

struct Device final : audio::Output
{
    std::array<audio::Status, 3> replies{};
    int attempts = 0;
    audio::Status open(audio::Attempt attempt, int channels) override
    {
        EXPECT(channels == 128 && int(attempt) == attempts && attempts < 3);
        return replies[attempts++];
    }
    void *deviceToken() override { return nullptr; }
    void update() override {}
    void listenerPosition(audio::Point) override {}
    void listenerOrientation(audio::Point, audio::Point) override {}
};

struct VoiceProbe final : audio::Voice
{
    int gainWrites = 0, pitchWrites = 0;
    bool readable = true;
    float gain = 1, pitch = 1;
    bool start() override { return true; }
    bool stop(bool) override { return true; }
    bool pause(bool) override { return true; }
    bool readGain(float &value) override { value = gain; return readable; }
    bool readPitch(float &value) override { value = pitch; return readable; }
    bool writeGain(float value) override { ++gainWrites; gain = value; return true; }
    bool writePitch(float value) override { ++pitchWrites; pitch = value; return true; }
    void position(audio::Point) override {}
    void velocity(audio::Point) override {}
    void orientation(audio::Point) override {}
    void occlusion(float, float) override {}
};

static void audioTests()
{
    using namespace dao::port::audio;
    VoiceProbe probe;
    probe.changeGain(0.5f);
    probe.changeGain(0.5f);
    probe.changePitch(1.5f);
    probe.changePitch(1.5f);
    EXPECT(probe.gainWrites == 1 && probe.pitchWrites == 1);
    probe.readable = false;
    probe.changeGain(1);
    probe.changePitch(1);
    EXPECT(probe.gain == 0.5f && probe.pitch == 1.5f);
    for (auto first : {Status::Failed, Status::Ready, Status::Busy})
        for (auto second : {Status::Failed, Status::Ready, Status::Busy})
            for (auto third : {Status::Failed, Status::Ready, Status::Busy})
            {
                Device device;
                device.replies = {first, second, third};
                const int expected = first != Status::Busy ? 1 : second != Status::Busy ? 2 : 3;
                EXPECT(initialize(device, 128) == device.replies[expected - 1]);
                EXPECT(device.attempts == expected);
            }
}

struct Physics final : simulation::Simulation
{
    int submissions = 0;
    float last = -1;
    void configure(float, int, bool) override {}
    void submit(float seconds) override { ++submissions; last = seconds; }
    unsigned finish() override { return unsigned(submissions); }
};

static void simulationTests()
{
    using namespace dao::port::simulation;
    Physics scene;
    int both = 0, single = 0;
    float carry = 0;
    auto step = [&](float dt, bool accumulated, bool paused) {
        return run(scene, dt, accumulated, paused, carry, [&] { ++both; }, [&] { ++single; });
    };
    EXPECT(!step(1.0f / 60, true, false) && scene.submissions == 0 && single == 0);
    EXPECT(step(0.001f, true, false) && single == 1 && carry == 0);
    EXPECT(step(0.25f, true, false) && scene.last == 0.1f && carry == 0);
    EXPECT(step(0.1f, true, true) && scene.last == 0 && both == 1);
    EXPECT(step(3.0f, false, false) && scene.last == 1 && both == 2);
    EXPECT(step(3.0f, false, true) && scene.last == 0 && both == 3);
    EXPECT(scene.finish() == 5);
}

namespace dao { namespace port { namespace visibility {
struct ProxyToken { int marker; };
struct ModelToken { bool released = false; };
}}}

struct ObjectProbe final : visibility::Objects
{
    int releases = 0;
    void enabled(visibility::Proxy, bool) override {}
    void unbounded(visibility::Proxy, bool) override {}
    void occluder(visibility::Proxy, bool) override {}
    void pose(visibility::Proxy, const visibility::Transform &) override {}
    void *releaseProxy(visibility::Proxy p) override
    {
        EXPECT(p && p->marker == ++releases);
        return &p->marker;
    }
    void releaseModel(visibility::Model m) override
    {
        EXPECT(!m->released && releases == 2);
        m->released = true;
    }
};

static void visibilityTests()
{
    using namespace visibility;
    const Transform transform{{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {13, 14, 15, 16}};
    const auto copy = fromRows(transform);
    EXPECT(copy.row0.y == 2 && copy.row1.w == 8 && copy.row2.x == 9 && copy.row3.z == 15);
    ObjectProbe backend;
    ProxyToken first{1}, second{2};
    ModelToken box;
    Proxy a = &first, b = &second;
    Model model = &box;
    int disposed = 0;
    auto dispose = [&](void *metadata) { EXPECT(*static_cast<int *>(metadata) == ++disposed); };
    release(backend, a, b, model, dispose);
    release(backend, a, b, model, dispose);
    EXPECT(!a && !b && !model && box.released && backend.releases == 2 && disposed == 2);
    ObjectProbe single;
    disposed = 0;
    a = &first;
    release(single, a, b, model, dispose);
    EXPECT(!a && single.releases == 1 && disposed == 1);
}

#define DAO_TEXT_PROVIDER_HEADER "Port/Providers/StandardText.h"
#define DAO_CALENDAR_PROVIDER_HEADER "Port/Providers/StandardCalendar.h"
#include "text_contract.h"
#define DAO_POOL_PROVIDER_HEADER "Port/Providers/StandardPool.h"
#define DAO_MACHINE_PROVIDER_HEADER "Port/Providers/StandardMachine.h"
#include "pool_contract.h"
#include "sync_contract.h"

int main()
{
    if (!poolContract() || !textAndCalendar() || !syncContract())
        return 1;
    networkTests();
    hostTests();
    windowTests();
    updaterTests();
    eventTests();
    threadTests();
    movieTests();
    audioTests();
    simulationTests();
    visibilityTests();
    auto lens = visibility::perspective(16, 9, 0.5f, 10);
    EXPECT(!lens.orthographic && lens.left == -8 && lens.top == 4.5f && lens.bottom == -4.5f);
    auto ortho = visibility::orthographic(-1, 4, -2, 6, 0.1f, 1000);
    EXPECT(ortho.orthographic && ortho.top == 6 && ortho.bottom == -2);
    vegetation::Wind wind;
    EXPECT(wind.matrices.size() == 7 && wind.rock.size() == 20 && wind.rustle.size() == 20);
    for (const auto &m : wind.matrices)
        for (unsigned i = 0; i < m.size(); ++i)
            EXPECT(m[i] == (i % 5 ? 0.0f : 1.0f));
    std::puts("Portable provider contracts passed.");
}
