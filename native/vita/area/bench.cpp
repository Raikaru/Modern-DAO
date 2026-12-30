#include "bench.h"
#include "trial.h"
#include "simd/simd.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <numeric>
#include <sstream>
#include <stdexcept>

#ifdef DAO_VITA
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#endif

namespace dao::vita {

std::uint64_t micros()
{
#ifdef DAO_VITA
    return sceKernelGetProcessTimeWide();
#else
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
#endif
}

Distribution distribution(std::vector<std::uint64_t> samples)
{
    if (samples.empty()) throw std::invalid_argument("EMPTY SAMPLE");
    std::sort(samples.begin(), samples.end());
    const auto n = samples.size();
    const auto tail = (n+99)/100;
    Distribution d;
    d.mean = std::accumulate(samples.begin(), samples.end(), 0.) / n;
    d.median = .5*(double(samples[(n-1)/2]) + samples[n/2]);
    d.p95 = samples[(n*95+99)/100 - 1];
    d.p99 = samples[(n*99+99)/100 - 1];
    d.worst = samples.back();
    d.slowestPercent = std::accumulate(samples.end()-tail, samples.end(), 0.) / tail;
    d.late = unsigned(samples.end() - std::upper_bound(samples.begin(), samples.end(), 33333));
    return d;
}

Input benchmarkInput(unsigned frame)
{
    // A fixed 30 Hz input tape. Advance and retrace, then pan both ways.
    Input input;
    if (frame < 48) input.forward = .53f;
    else if (frame < 96) input.forward = -.53f;
    else if (frame < 138) input.lookX = .55f;
    else input.lookX = -.55f;
    return input;
}

namespace {
#ifdef DAO_VITA
constexpr const char *platform = "vita";
#else
constexpr const char *platform = "host";
#endif

} // namespace

Clocks clocks()
{
#ifdef DAO_VITA
    auto value = [](int rc) { return rc < 0 ? -1 : rc; };
    return {value(scePowerGetArmClockFrequency()),value(scePowerGetGpuClockFrequency()),
            value(scePowerGetBusClockFrequency()),value(scePowerGetGpuXbarClockFrequency()),
            value(scePowerGetBatteryTemp()),value(scePowerGetBatteryLifePercent())};
#else
    return {};
#endif
}

std::int64_t threadTicks()
{
#ifdef DAO_VITA
    SceKernelThreadInfo t{};
    t.size = sizeof(t);
    if (sceKernelGetThreadInfo(SCE_KERNEL_THREAD_ID_SELF, &t) == 0) return t.runClocks;
#endif
    return -1;
}

namespace {
std::int64_t delta(std::int64_t begin, std::int64_t end)
{
    return begin < 0 || end < begin ? -1 : end - begin;
}

struct Measurements {
    Clocks initial = clocks(), final;
    MemorySample start = sampleMemory(), end{};
    std::int64_t peak = start.heapUsed;
    std::int64_t threadStart = -1, elapsedTicks = -1;
    std::uint64_t startUs = 0, elapsed = 0;

    void sample() { peak = std::max(peak,sampleMemory().heapUsed); }
    void begin()
    {
        start = sampleMemory();
        peak = std::max(peak,start.heapUsed);
        initial = clocks();
        threadStart = threadTicks();
        startUs = micros();
    }
    void finish()
    {
        elapsed = micros() - startUs;
        elapsedTicks = delta(threadStart, threadTicks());
        final = clocks();
        end = sampleMemory();
        peak = std::max(peak,end.heapUsed);
    }
};

struct Result {
    Measurements m;
    unsigned width = 0, height = 0, shapes = 0, actors = 0;
    const char *workload = nullptr;
    PhysicsReport physics;
    std::vector<std::uint64_t> times;
    double motion = 0, rays = 0, rigid = 0, cloth = 0;
    double simulation = 0, preparation = 0, submission = 0, waiting = 0, gpu = 0;
    double triangles = 0, draws = 0;
    bool gpuAvailable = true, correct = true;
    std::uint64_t calls = 0;
    gfx::Usage resources{};
};

class Report {
public:
    Report(const Benchmark &job, const AssetPack &data)
        : run(job.run), label(areaName(job.area)), crc(data.header.collisionCrc32), bytes(data.fileSize)
    {
        stream << std::fixed << std::setprecision(3)
               << "run_id,platform,box3d_revision,area,collision_crc,dav_bytes,workload,kernel,controllers,"
                  "width,height,samples,mean_us,median_us,p95_us,p99_us,worst_us,fps,low1_fps,over_33333,"
                  "movement_us,rays_us,rigid_us,cloth_us,simulation_us,prepare_us,submit_us,wait_us,gpu_us,"
                  "draws,triangles,actors,shapes,bodies,particles,moves,grounded,blocked,rays,hits,contacts,"
                  "triggers,finite,correct,digest,neon_calls,elapsed_us,thread_ticks,"
                  "arm_mhz,gpu_mhz,bus_mhz,xbar_mhz,dram_mhz,battery_centi_c,battery_pct,"
                  "end_arm_mhz,end_gpu_mhz,end_bus_mhz,end_xbar_mhz,end_battery_centi_c,end_battery_pct,"
                  "peak_heap,heap_used,heap_free,free_blocks,largest_free,fragmentation_pct,"
                  "user_free,cdram_free,phycont_free,allocations,requested_bytes,"
                  "geometry_bytes,texture_bytes,target_bytes,staging_bytes,instance_bytes,status\n";
    }

    void append(const Result &r)
    {
        const auto &p = r.physics;
        const auto &m = r.m;
        const auto &a = m.initial, &b = m.final;
        const auto &e = m.end;
        const auto &g = r.resources;
        const auto d = distribution(r.times);
        const auto n = r.times.size();
        const double fragmentation = e.largestFree >= 0 && e.heapFree > 0 ?
            100.*(1.-double(e.largestFree)/e.heapFree) : -1.;
        const bool video = r.width != 0;
        stream << run << ',' << platform << ',' << DAO_BOX_REVISION << ',' << label << ',' << crc
               << ',' << bytes << ',' << r.workload << ',' << (usingNeon() ? "neon" : "scalar")
               << ',' << p.controllers << ',' << r.width << ',' << r.height << ',' << n
               << ',' << d.mean << ',' << d.median << ',' << d.p95 << ',' << d.p99 << ',' << d.worst
               << ',' << (video && d.mean > 0 ? 1.e6/d.mean : -1)
               << ',' << (video && d.slowestPercent > 0 ? 1.e6/d.slowestPercent : -1)
               << ',' << d.late << ',' << r.motion/n << ',' << r.rays/n << ',' << r.rigid/n << ',' << r.cloth/n
               << ',' << r.simulation/n << ',' << r.preparation/n << ',' << r.submission/n << ',' << r.waiting/n
               << ',' << (video && r.gpuAvailable ? r.gpu/n : -1)
               << ',' << r.draws/n << ',' << r.triangles/n << ',' << r.actors << ',' << r.shapes
               << ',' << p.bodies << ',' << p.particles << ',' << p.moves << ',' << p.grounded
               << ',' << p.blocked << ',' << p.rays << ',' << p.rayHits << ',' << p.contacts
               << ',' << p.triggers << ',' << p.finiteTicks << ',' << p.correctTicks << ',' << p.digest
               << ',' << r.calls << ',' << m.elapsed << ',' << m.elapsedTicks
               << ',' << a.arm << ',' << a.gpu << ',' << a.bus << ',' << a.crossbar << ",-1,"
               << a.batteryTemp << ',' << a.batteryPercent << ',' << b.arm << ',' << b.gpu
               << ',' << b.bus << ',' << b.crossbar << ',' << b.batteryTemp << ',' << b.batteryPercent
               << ',' << m.peak << ',' << e.heapUsed << ',' << e.heapFree << ',' << e.heapBlocks
               << ',' << e.largestFree << ',' << fragmentation << ',' << e.userFree << ',' << e.cdramFree
               << ',' << e.phycontFree << ',' << delta(m.start.allocations, e.allocations)
               << ',' << delta(m.start.allocatedBytes, e.allocatedBytes)
               << ',' << g.geometryBytes << ',' << g.textureBytes << ',' << g.targetBytes
               << ',' << g.stagingBytes << ',' << g.instanceBytes << ',' << (r.correct ? "PASS" : "FAIL") << '\n';
    }

    std::string str() const { return stream.str(); }
private:
    std::string run;
    const char *label;
    std::uint32_t crc, bytes;
    std::ostringstream stream;
};

void checkCancel(const Benchmark &job)
{
    if (job.cancel && job.cancel()) throw std::runtime_error("CANCELLED");
}

void progress(const Benchmark &job, const char *what, int percent)
{
    checkCancel(job);
    if (job.progress) job.progress(what,percent);
}
} // namespace

std::string physicsBenchmark(const Benchmark &job)
{
    progress(job,"LOADING COLLISION",0);
    const auto pack = AssetPack::load(job.directory,job.area,false);
    Report csv(job,pack);
    const unsigned variants = neonAvailable() ? 2 : 1;
    unsigned completed = 0;
    for (const auto workload : {Workload::motion,Workload::mixed}) {
        for (const unsigned controllers : {1u,4u,16u,32u,64u}) {
            std::uint32_t digest = 0;
            unsigned contacts = 0, triggers = 0;
            for (unsigned kernel = 0; kernel < variants; ++kernel) {
                selectNeon(kernel != 0);
                Result r;
                r.workload = workload == Workload::motion ? "motion" : "mixed";
                char label[64];
                std::snprintf(label,sizeof(label),"%s   %s   %u CONTROLLERS",
                              usingNeon() ? "NEON" : "SCALAR", r.workload,controllers);
                progress(job,label,int(completed*100/(10*variants)));
                auto scene = pack.makePhysics();
                r.shapes = unsigned(scene->shapeCount());
                r.actors = unsigned(scene->actorCount());
                unsigned tick = 0;
                const auto calls = neonCalls();
                r.m.begin();
                r.physics = scene->run(workload,controllers,physicsSamples,micros,[&] {
                    if (!(tick++ % 12)) r.m.sample();
                    return job.cancel && job.cancel();
                });
                r.m.finish();
                r.calls = neonCalls()-calls;
                const auto &p = r.physics;
                if (p.cancelled) throw std::runtime_error("CANCELLED");
                if (!kernel) {
                    digest = p.digest;
                    contacts = p.contacts;
                    triggers = p.triggers;
                }
                r.correct = p.passed() && p.ticks.size() == physicsSamples && p.digest == digest &&
                            p.contacts == contacts && p.triggers == triggers &&
                            (!usingNeon() || workload != Workload::mixed || r.calls > 0);
                for (const auto &t : p.ticks) {
                    r.times.push_back(t.totalUs);
                    r.motion += t.movementUs;
                    r.rays += t.raysUs;
                    r.rigid += t.bodiesUs;
                    r.cloth += t.clothUs;
                }
                csv.append(r);
                ++completed;
            }
        }
    }
    return csv.str();
}

std::string graphicsBenchmark(const Benchmark &job, Renderer &renderer)
{
    progress(job,"LOADING GEOMETRY",0);
    selectNeon(neonAvailable());
    auto pack = AssetPack::load(job.directory,job.area,true,textureBudget);
    const auto staging = sampleMemory();
    Report csv(job,pack);
    Scene scene(std::move(pack),renderer);
    Frame frame;
    unsigned index = 0;
    for (const Resolution size : sizes) {
        const auto w = size.width, h = size.height;
        char label[64];
        std::snprintf(label,sizeof(label),"WALK TEST   %u X %u",w,h);
        progress(job,label,int(index++*100/3));
        renderer.resize(w,h);
        scene.reset();
        Result r;
        r.m.peak = std::max(r.m.peak,staging.heapUsed);
        r.actors = unsigned(scene.physics().actorCount());
        r.shapes = unsigned(scene.physics().shapeCount());
        r.width = w;
        r.height = h;
        r.workload = "render";
        r.physics.controllers = 1;
        r.resources = renderer.usage();
        r.times.reserve(graphicsSamples);
        const Overlay display{Overlay::Mode::minimal,w,h};
        for (unsigned i = 0; i < 12; ++i) {
            checkCancel(job);
            scene.prepare(frame,w,h);
            drawHud(frame,scene,display);
            renderer.render(frame);
        }
        const auto calls = neonCalls();
        r.m.begin();
        auto previous = micros();
        for (unsigned i = 0; i < graphicsSamples; ++i) {
            checkCancel(job);
            const auto start = micros();
            scene.tick(benchmarkInput(i),micros);
            const auto moved = micros();
            scene.prepare(frame,w,h);
            drawHud(frame,scene,display);
            const auto prepared = micros();
            const auto render = renderer.render(frame);
            const auto end = micros();
            r.times.push_back(end - previous);
            previous = end;
            r.motion += scene.physicsUs();
            r.simulation += moved - start;
            r.preparation += prepared - moved;
            r.submission += 1000*render.cpuMs;
            r.waiting += 1000*render.waitMs;
            if (render.gpuMs < 0) r.gpuAvailable = false;
            else r.gpu += 1000*render.gpuMs;
            r.draws += render.draws;
            r.triangles += render.triangles;
            const auto v = scene.physics().feet();
            r.physics.finiteTicks += std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
            r.physics.correctTicks += scene.stats().visible > 0 && render.draws > 0;
            if (i%60 == 59) r.m.sample();
        }
        r.m.finish();
        r.calls = neonCalls()-calls;
        r.physics.moves = scene.stats().moves;
        r.physics.blocked = scene.stats().blocked;
        r.correct = r.physics.finiteTicks == graphicsSamples && r.physics.correctTicks == graphicsSamples &&
                    scene.stats().travelled > .25f;
        csv.append(r);
    }
    return csv.str();
}

void replayPhoto(const Benchmark &job, Scene &scene, Frame &frame, bool walking)
{
    const auto *t = job.trial;
    const unsigned w = t ? t->width() : 960, h = t ? t->height() : 544;
    const unsigned ticks = t ? t->ticks() : walking ? 25u : 0u;
    for (unsigned i = 0; i < ticks; ++i) {
        if (!(i%12)) checkCancel(job);
        scene.tick(t ? t->frame(i) : Input{0,.6f});
        // Resident LOD is view-dependent. Replay its visual updates even
        // when the intermediate frames do not need a graphics submission.
        if (i+1 < ticks && scene.pack().population.count) scene.prepare(frame,w,h);
    }
}

gfx::Image screenshot(const Benchmark &job, Renderer &renderer, bool walking)
{
    progress(job,"CAPTURING AREA",0);
    const auto *t = job.trial;
    selectNeon(neonAvailable() && (!t || t->autoKernel()));
    const unsigned w = t ? t->width() : 960, h = t ? t->height() : 544;
    renderer.resize(w,h);
    Scene scene(AssetPack::load(job.directory,job.area,true,t ? t->budget() : textureBudget),renderer,
                t ? t->actorLimit() : Population::capacity);
    Frame frame;
    replayPhoto(job,scene,frame,walking);
    scene.prepare(frame,w,h);
    drawHud(frame,scene,{Overlay::Mode::minimal,w,h});
    return captureFrame(job,renderer,frame);
}

gfx::Image captureFrame(const Benchmark &job, Renderer &renderer, const Frame &frame)
{
    // Let prioritised mips arrive before readback. Never stall indefinitely
    // on media errors or when the resident set exceeds the pool.
    if (renderer.textureStats().poolBytes) {
        const auto start = micros();
        for (unsigned i = 0; i < 120 && micros()-start < 2000000; ++i) {
            checkCancel(job);
            renderer.render(frame);
            const auto cache = renderer.textureStats();
            if (!cache.pending || cache.errors) break;
        }
    }
    gfx::Image image{};
    renderer.render(frame,&image);
    if (image.width != 960 || image.height != 544 || image.rgba.size() != 960*544*4 ||
        image.format != gfx::Format::rgba8)
        throw std::runtime_error("NO CAPTURE");
    return image;
}
} // namespace dao::vita
