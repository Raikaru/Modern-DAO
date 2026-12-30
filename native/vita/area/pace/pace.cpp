#include "records.h"
#include "../trial.h"
#include "../simd/simd.h"

#include <array>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

#ifdef DAO_VITA
#include <psp2/display.h>
#else
#include <chrono>
#include <thread>
#endif

namespace dao::vita::pace {
namespace {
#ifdef DAO_VITA
constexpr const char *platform = "vita";
constexpr bool requireDisplay = true;
#else
constexpr const char *platform = "host";
constexpr bool requireDisplay = false;
#endif

struct Pacer {
#ifdef DAO_VITA
    unsigned previous = unsigned(sceDisplayGetVcount());
    void wait(unsigned pulses)
    {
        // Match App::play, including natural unsigned vcount wraparound.
        while (refreshDelta(unsigned(sceDisplayGetVcount()),previous) < pulses)
            if (sceDisplayWaitVblankStart() < 0) throw std::runtime_error("VBLANK FAILED");
        previous = unsigned(sceDisplayGetVcount());
    }
#else
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous = Clock::now();
    void wait(unsigned pulses)
    {
        std::this_thread::sleep_until(previous + std::chrono::nanoseconds(1000000000LL * pulses / 60));
        previous = Clock::now();
    }
#endif
};

void checkCancel(const Benchmark &job)
{
    if (job.cancel && job.cancel()) throw std::runtime_error("CANCELLED");
}

struct Tracking {
    Renderer &renderer;
    explicit Tracking(Renderer &r) : renderer(r) { renderer.trackPresentation(true); }
    ~Tracking() { renderer.trackPresentation(false); }
};

struct Snapshot {
    SceneStats scene;
    texture_cache::Stats cache;
    MemorySample memory;
    Clocks clock;
    std::int64_t ticks;
    std::uint64_t calls;
};

Snapshot snapshot(const Scene &scene, Renderer &renderer)
{
    return {scene.stats(), renderer.textureStats(), sampleMemory(), clocks(), threadTicks(), neonCalls()};
}

struct Window {
    Snapshot begin{}, end{};
    unsigned first = 0, count = 0, pending = 0;
    std::int64_t peak = -1;
    std::uint64_t elapsed = 0, work = 0, move = 0, simulate = 0, prepare = 0, pace = 0;
    std::uint64_t draws = 0, triangles = 0, player = 0, companion = 0, visible = 0, full = 0;
    std::uint64_t residents = 0, residentDraws = 0, updates = 0, contacts = 0;
    double submit = 0, wait = 0, gpu = 0;
    bool good = true, gpuAvailable = true;

    void add(const Window &w)
    {
        if (!count) {
            begin = w.begin;
            first = w.first;
        }
        end = w.end;
        count += w.count;
        pending = std::max(pending, w.pending);
        peak = std::max(peak, w.peak);
        elapsed += w.elapsed;
        work += w.work;
        move += w.move;
        simulate += w.simulate;
        prepare += w.prepare;
        pace += w.pace;
        draws += w.draws;
        triangles += w.triangles;
        player += w.player;
        companion += w.companion;
        residents += w.residents;
        residentDraws += w.residentDraws;
        updates += w.updates;
        contacts += w.contacts;
        visible += w.visible;
        full += w.full;
        submit += w.submit;
        wait += w.wait;
        gpu += w.gpu;
        good &= w.good;
        gpuAvailable &= w.gpuAvailable;
    }
};

std::int64_t delta(std::int64_t start, std::int64_t end)
{
    return start < 0 || end < start ? -1 : end - start;
}

double reading(double value)
{
    return std::isfinite(value) && value >= 0 ? std::max(0.,value) : -1.;
}

void writeClocks(std::ostream &out, const Clocks &c)
{
    out << ',' << c.arm << ',' << c.gpu << ',' << c.bus << ',' << c.crossbar
        << ',' << c.batteryTemp << ',' << c.batteryPercent;
}

void writeRow(std::ostream &out, const Benchmark &job, const AssetPack &pack,
              const gfx::Usage &usage, const Window &w, const detail::Timeline &timeline,
              bool paced, const std::string &block, bool campaign)
{
    const bool twoPulses = paced && (!job.trial || job.trial->displayPacer());
    const auto c = timeline.cadence(w.first, w.count, twoPulses);
    const auto &d = c.complete ? c.displayed : c.process;
    const auto &a = w.begin, &b = w.end;
    const auto &m = b.memory;
    const auto &t = b.cache;
    const double n = w.count;
    const double fragmentation = m.largestFree >= 0 && m.heapFree > 0
        ? std::clamp(100. * (1. - double(m.largestFree)/m.heapFree), 0., 100.) : -1.;
    const double distance = reading(b.scene.travelled - a.scene.travelled);
    const double companionDistance = reading(b.scene.companionTravelled - a.scene.companionTravelled);
    const auto *trial = job.trial;
    const bool party = pack.hasCompanion() && (!trial || trial->actorLimit());
    // User-supplied tours also support static camera and turning-only tests.
    const bool traversal = trial || w.count != measuredFrames ||
        (distance > .25 && (!party || (w.companion && companionDistance > .25)));
    const bool valid = traversal && w.good && d.mean > 0 && !t.errors && distance >= 0 && companionDistance >= 0
                       && (trial || w.first == 0 || b.scene.moves > a.scene.moves)
                       && (c.complete || (!requireDisplay && !c.presentations));
    out << job.run << ',' << platform << ',' << (c.complete ? "display" : "process")
        << ',' << DAO_BOX_REVISION << ',' << (campaign ? "campaign" : areaName(job.area)) << ',' << pack.header.collisionCrc32
        << ',' << pack.fileSize << ',' << (usingNeon() ? "neon" : "scalar")
        << ',' << (paced ? "paced" : "uncapped") << ',' << (trial ? trial->width() : 960)
        << ',' << (trial ? trial->height() : 544) << ',' << block
        << ',' << w.count << ',' << w.elapsed << ',' << delta(a.ticks,b.ticks)
        << ',' << d.mean << ',' << d.median << ',' << d.p95 << ',' << d.p99 << ',' << d.worst
        << ',' << (d.mean > 0 ? 1.e6/d.mean : -1.)
        << ',' << (d.slowestPercent > 0 ? 1.e6/d.slowestPercent : -1.)
        << ',' << d.late << ',' << c.process.mean << ',' << c.process.p99
        << ',' << w.work/n << ',' << w.move/n << ',' << w.simulate/n << ',' << w.prepare/n
        << ',' << reading(w.submit/n) << ',' << reading(w.wait/n) << ',' << w.pace/n
        << ',' << (w.gpuAvailable ? reading(w.gpu/n) : -1.)
        << ',' << w.draws/n << ',' << w.triangles/n << ',' << b.scene.moves - a.scene.moves
        << ',' << distance << ',' << w.player/n << ',' << b.scene.blocked - a.scene.blocked
        << ',' << unsigned(party) << ',' << b.scene.companionMoves - a.scene.companionMoves
        << ',' << companionDistance << ',' << w.companion/n
        << ',' << b.scene.companionBlocked - a.scene.companionBlocked << ',' << b.calls - a.calls
        << ',' << c.presentations << ',' << c.intervals << ',' << w.count - c.presentations
        << ',' << c.dropped << ',' << (c.presentations ? c.ready.mean : -1.)
        << ',' << (c.presentations ? c.ready.p95 : -1.)
        << ',' << (c.presentations ? double(c.presented)/c.presentations : -1.)
        << ',' << (c.intervals ? c.displayed.mean : -1.) << ',' << (c.intervals ? c.displayed.p99 : -1.)
        << ',' << c.vblanks << ',' << c.lost << ',' << t.budgetBytes << ',' << t.poolBytes
        << ',' << t.tailBytes << ',' << t.stagingBytes << ',' << w.visible << ',' << w.full
        << ',' << (w.visible ? 100.*w.full/w.visible : -1.) << ',' << w.pending
        << ',' << t.readBytes - a.cache.readBytes << ',' << t.loads - a.cache.loads
        << ',' << t.evictions - a.cache.evictions << ',' << t.errors - a.cache.errors;
    writeClocks(out, a.clock);
    writeClocks(out, b.clock);
    out << ',' << w.peak << ',' << m.heapUsed << ',' << m.heapFree << ',' << m.heapBlocks
        << ',' << m.largestFree << ',' << fragmentation << ',' << m.userFree << ',' << m.cdramFree
        << ',' << m.phycontFree << ',' << delta(a.memory.allocations,m.allocations)
        << ',' << delta(a.memory.allocatedBytes,m.allocatedBytes) << ',' << usage.geometryBytes
        << ',' << usage.textureBytes << ',' << usage.targetBytes << ',' << usage.stagingBytes
        << ',' << usage.instanceBytes;
    if (trial)
        out << ',' << trial->crc() << ',' << unsigned(trial->displayPacer()) << ',' << trial->actorLimit()
            << ',' << w.residents/n << ',' << w.residentDraws/n << ',' << w.updates
            << ',' << w.contacts/n << ",102";
    out << ',' << (valid ? "PASS" : "FAIL") << '\n';
}
} // namespace

static std::string measure(const Benchmark &job, Renderer &renderer, bool paced, const LiveRun *live)
{
    if (job.run.empty() || job.run.size() > 64 ||
        job.run.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-") != std::string::npos ||
        job.run.front() == '-' || job.run.front() == '_')
        throw std::invalid_argument("INVALID RUN ID");
    checkCancel(job);
    if (!live && job.progress) job.progress("LOADING GEOMETRY",0);
    const auto *trial = job.trial;
    const unsigned width = trial ? trial->width() : 960, height = trial ? trial->height() : 544;
    selectNeon(neonAvailable() && (!trial || trial->autoKernel()));
    std::unique_ptr<Scene> standalone;
    if (!live) {
        renderer.resize(width,height);
        standalone=std::make_unique<Scene>(AssetPack::load(job.directory,job.area,true,
            trial ? trial->budget() : textureBudget),renderer,trial ? trial->actorLimit() : Population::capacity);
    }
    const auto &scene=live ? live->scene : *standalone;
    const auto &pack = scene.pack();
    const auto usage = renderer.usage();
    std::array<Window,blocks+1> windows{};
    Window total;
    detail::Timeline timeline;
    std::vector<unsigned> seen(pack.header.textures);
    Frame frame;
    // The wire format stays at 1.02. Since 1.03 the one-refresh tour
    // uses two different views of each 30 Hz tick, never double-speed input.
    const bool fullRate = trial && !trial->displayPacer();
    frame.paced = paced && !fullRate;
    const unsigned viewsPerTick = fullRate ? 2 : 1;
    const Overlay overlay{Overlay::Mode::minimal,width,height};
    unsigned index = 0;
    {
        Tracking track(renderer);
        auto latest = snapshot(scene,renderer);
        Pacer pacer;
        auto previous = micros();
        for (unsigned block = 0; block <= blocks; ++block) {
            auto &w = windows[block];
            w.begin = latest;
            w.peak = latest.memory.heapUsed;
            w.first = index;
            w.count = block ? graphicsSamples : warmupFrames;
            for (unsigned i = 0; i < w.count; ++i) {
                checkCancel(job);
                const auto start = micros();
                const auto subframe = index % viewsPerTick;
                if (!subframe) {
                    const auto tick = block ? (index-warmupFrames)/viewsPerTick : 0;
                    const auto controls = !block ? Input{} : trial ? trial->frame(tick) : input(i);
                    if (live) live->tick(controls);
                    else standalone->tick(controls,micros);
                }
                const auto moved = micros();
                const float fraction=float(subframe+1)/viewsPerTick;
                if (live) live->prepare(frame,fraction);
                else standalone->prepare(frame,width,height,fraction);
                drawHud(frame,scene,overlay);
                const auto prepared = micros();
                const auto render = renderer.render(frame);
                const auto submitted = micros();
                w.work += submitted - start;
                if (!subframe) w.move += scene.physicsUs();
                w.simulate += moved - start;
                w.prepare += prepared - moved;
                w.submit += 1000.*render.cpuMs;
                w.wait += 1000.*render.waitMs;
                if (render.gpuMs >= 0) w.gpu += 1000.*render.gpuMs;
                else w.gpuAvailable = false;
                w.draws += render.draws;
                w.triangles += render.triangles;
                w.player += scene.stats().playerDraws;
                w.companion += scene.stats().companionDraws;
                w.residents += scene.stats().residents;
                w.residentDraws += scene.stats().residentDraws;
                w.updates += scene.stats().residentUpdates;
                w.contacts += renderer.contactsDrawn();
                const auto feet = scene.physics().feet();
                w.good &= std::isfinite(feet.x) && std::isfinite(feet.y) && std::isfinite(feet.z)
                          && scene.stats().visible && render.draws;
                ++index;
                const auto cache = renderer.textureStats();
                if (cache.poolBytes) {
                    w.visible += cache.visible;
                    w.full += cache.full;
                    w.pending = std::max(w.pending,cache.pending);
                } else {
                    // An eager upload has no cache, but every visible texture
                    // is fully resident. Count each texture once per frame.
                    for (const auto &draw : frame.batches) {
                        const auto tex = pack.meshes[draw.mesh].texture;
                        if (seen[tex] == index) continue;
                        seen[tex] = index;
                        ++w.visible;
                        ++w.full;
                    }
                }
                if ((i+1)%60 == 0 && i+1 < w.count)
                    w.peak = std::max(w.peak,sampleMemory().heapUsed);
                if (paced) {
                    const auto before = micros();
                    pacer.wait(fullRate ? 1 : 2);
                    w.pace += micros() - before;
                }
                const auto now = micros();
                w.elapsed += now - previous;
                timeline.put(render.serial,now - previous);
                previous = now;
                timeline.poll(renderer);
            }
            latest = snapshot(scene,renderer);
            w.end = latest;
            w.peak = std::max(w.peak,latest.memory.heapUsed);
            if (block) total.add(w);
        }
    }
    // One or two queued frames may still own the display. Reuse the last
    // view without new tickets or readback and allow normal buffer rotation
    // to retire the final callbacks outside both measurement and scoring.
    timeline.poll(renderer);
    for (unsigned i = 0; i < 2 && timeline.pending(); ++i) {
        checkCancel(job);
        renderer.render(frame);
        timeline.poll(renderer);
    }
    checkCancel(job);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(3);
    if (trial) {
        constexpr std::string_view header(columns);
        out << header.substr(0,header.rfind(','))
            << ",plan_crc,display_pacer,actor_limit,residents,resident_draws,resident_updates,contacts_drawn,revision,status\n";
    } else out << columns << '\n';
    for (unsigned block = 0; block <= blocks; ++block)
        writeRow(out,job,pack,usage,windows[block],timeline,paced,block ? std::to_string(block) : "warmup",live!=nullptr);
    writeRow(out,job,pack,usage,total,timeline,paced,"total",live!=nullptr);
    return out.str();
}

std::string benchmark(const Benchmark &job, Renderer &renderer, bool paced)
{
    return measure(job,renderer,paced,nullptr);
}

std::string campaign(const Benchmark &job, Renderer &renderer, const LiveRun &live)
{
    if (!job.trial || !live.tick || !live.prepare) throw std::invalid_argument("INVALID LIVE TOUR");
    return measure(job,renderer,true,&live);
}
} // namespace dao::vita::pace
