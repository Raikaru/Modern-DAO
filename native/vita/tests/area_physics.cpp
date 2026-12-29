#include "../area/physics.h"
#include "../area/follower.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Engine = dao::vita::Physics;
using dao::vita::Workload;
using namespace dao::collision;

void check(bool ok, const char *what)
{
    if (!ok) throw std::runtime_error(what);
}

bool near(float a, float b) { return std::abs(a - b) < .001f; }

std::uint64_t now()
{
    static std::uint64_t sample = 0;
    return ++sample; // verify how samples are partitioned, independent of host speed
}

unsigned calls = 0;
bool stopAfterTwo() { return calls++ == 2; }

Shape box(Vec3 at, Vec3 half, unsigned mask = 0x20)
{
    Shape shape;
    shape.local.position = at;
    shape.extents = half;
    shape.mask = mask;
    return shape;
}

Area floor()
{
    Area area;
    auto &actor = area.actors.emplace_back();
    actor.shapes.push_back(box({0, 0, -.5f}, {12, 12, .5f}));
    return area;
}

void player()
{
    auto area = floor();
    auto &actor = area.actors.front();
    actor.shapes.push_back(box({0, 0, .125f}, {.5f, 1, .125f}));
    actor.shapes.push_back(box({3.25f, 0, 1.5f}, {.25f, 3, 1.5f}));
    actor.shapes.push_back(box({-4, 0, .45f}, {.5f, .5f, .05f}, 0x01000020));
    actor.shapes.push_back(box({-5, 0, .45f}, {.5f, .5f, .05f}, 0x02000000));
    Engine physics(area);
    check(physics.actorCount() == 1 && physics.shapeCount() == 5, "area counts");
    check(!physics.spawned() && !physics.move(.1f, 0).accepted, "unplaced movement");
    check(!physics.spawn({100, 0, 0}) && !physics.spawn({}, -1), "invalid spawn");
    check(!physics.ray({}, {}).has_value(), "zero-length ray");
    const auto ray = physics.ray({-4, 0, 2}, {0, 0, -4}, 0x20);
    check(ray && near(ray->point.z, .5f), "ray sees non-walkable box");
    const auto ground = physics.terrain({-4, 0, .5f});
    check(ground && near(ground->point.z, 0), "terrain skips non-walkable layer");
    const auto indoor = physics.terrain({-5, 0, .45f});
    check(indoor && near(indoor->point.z, .5f), "indoor floor layer");
    check(physics.spawn({-2, 0, .3f}) && near(physics.feet().z, 0), "spawn feet on floor");
    for (unsigned i = 0; i < 96; ++i) {
        const auto step = physics.move(.0625f, 0);
        check(step.accepted && step.ground && near(step.feet.y, 0), "walk on floor");
        if (i == 31) check(near(step.feet.z, .25f), "step up");
        if (i == 95) check(step.side && near(step.feet.x, 2.69f), "wall clearance");
    }
    check(physics.snap({0, 11.8f, .7f}) && near(physics.feet().z, 0), "snap");
    check(!physics.snap({100, 100, 0}) && near(physics.feet().y, 11.8f), "failed snap preserves feet");
    check(!physics.move(0, 2).accepted && near(physics.feet().y, 11.8f), "stop at a void");
    check(!physics.move(std::numeric_limits<float>::infinity(), 0).accepted, "nonfinite displacement");
}

void exercise(Engine &physics, unsigned frames, bool synthetic)
{
    const auto start = physics.feet();
    const auto shapes = physics.shapeCount();
    for (const auto workload : {Workload::motion, Workload::mixed}) {
        const bool mixed = workload == Workload::mixed;
        for (unsigned count : {1u, 4u, 16u, 32u, 64u}) {
            const auto report = physics.run(workload, count, frames, now);
            std::printf("%s count=%u ticks=%zu moves=%u grounded=%u blocked=%u rays=%u hits=%u contacts=%u "
                        "triggers=%u finite=%u correct=%u digest=%08x\n",
                        mixed ? "mixed" : "motion", count, report.ticks.size(), report.moves, report.grounded,
                        report.blocked, report.rays, report.rayHits, report.contacts, report.triggers,
                        report.finiteTicks, report.correctTicks, report.digest);
            check(report.passed() && report.ticks.size() == frames, "physics report");
            check(report.controllers == count && report.rays == frames*count, "all controllers measured");
            check(report.bodies == (mixed ? 8u : 0u) && report.particles == (mixed ? 64u : 0u),
                  "mixed dataset counts");
            if (synthetic) {
                check(report.grounded == report.moves && report.rayHits == report.rays && !report.blocked,
                      "every flat-floor move had support");
                if (mixed) check(report.contacts && report.triggers, "trigger and contact events");
            }
            for (const auto &tick : report.ticks) {
                check(tick.movementUs == 1 && tick.raysUs == 1 && tick.bodiesUs == unsigned(mixed) &&
                      tick.clothUs == unsigned(mixed) && tick.totalUs == (mixed ? 4u : 2u), "ordered timings");
            }
            check(physics.shapeCount() == shapes && near(physics.feet().x, start.x) &&
                  near(physics.feet().y, start.y) && near(physics.feet().z, start.z), "scene restored");
            if (count == 4) {
                calls = 0;
                const auto stopped = physics.run(workload, count, frames, now, stopAfterTwo);
                check(stopped.cancelled && !stopped.passed() && stopped.ticks.size() == 2, "cancelled tick");
                const auto replay = physics.run(workload, count, frames, now);
                check(replay.passed() && replay.digest == report.digest, "repeatable result digest");
            }
        }
    }
}

void follow()
{
    auto area = floor();
    // A full-height wall lies between the two start positions.
    area.actors.front().shapes.push_back(box({0,0,1.5f},{4,.25f,1.5f}));
    Engine world(area);
    check(world.spawn({0,2,0}), "leader placement");
    dao::vita::PartyMember member{1,1,{0,-1,0},0,1.6f,.35f};
    dao::vita::Follower ally;
    ally.reset(world,member,.35f,0);
    unsigned blocked = 0;
    for (unsigned i = 0; i < 120; ++i) {
        const auto step = ally.tick(world);
        blocked += step.blocked;
        check(step.travelled <= .106f && ally.feet().y < -.49f, "party cannot cross a solid wall");
    }
    check(blocked && near(world.feet().y,2), "leader unaffected by blocked party");
    member.spawn[0] = 20;
    bool rejected = false;
    try { ally.reset(world,member,.35f,0); }
    catch (const std::runtime_error &) { rejected = true; }
    check(rejected, "no unsupported placement");

    // Moving through a waypoint can rotate the formation across a wall.
    // A saved start stays exact, while an arrival tries reachable ground.
    check(world.snap({0,.6f,0}), "arrival leader");
    member.spawn[0]=0;
    member.spawn[1]=-.7f;
    ally.reset(world,member,.35f,0,true);
    const auto beside = ally.feet();
    check(beside.y>.5f && std::hypot(beside.x,beside.y-.6f)>.7f, "arrival crossed wall");
    ally.reset(world,member,.35f,0,true);
    check(near(beside.x,ally.feet().x) && near(beside.y,ally.feet().y), "arrival drift");
    check(world.snap({0,11.9f,0}), "ledge leader");
    member.spawn[1]=13;
    ally.reset(world,member,.35f,0,true);
    check(ally.feet().y<12 && world.terrain(ally.feet()) && near(world.feet().y,11.9f), "ledge arrival");
    auto small = floor();
    small.actors.front().shapes.front().extents = {.3f,.3f,.5f};
    Engine isolated(small);
    check(isolated.spawn({0,0,0}), "isolated leader");
    rejected=false;
    try { ally.reset(isolated,member,.35f,0,true); }
    catch (const std::runtime_error &) { rejected=true; }
    check(rejected,"unsupported arrival did not stop transition");
}

void synthetic()
{
    player();
    follow();
    Engine physics(floor());
    check(physics.spawn({0, 0, 0}), "benchmark placement");
    exercise(physics, 36, true);
    bool rejected = false;
    try { physics.run(Workload::motion, 3, 1, now); }
    catch (const std::invalid_argument &) { rejected = true; }
    check(rejected, "unsupported crowd size");
    rejected = false;
    const unsigned char bad[8]{};
    try { Engine invalid(bad, sizeof(bad)); }
    catch (const std::runtime_error &) { rejected = true; }
    check(rejected, "bad envelope");
}

void recorded(char **args)
{
    std::ifstream input(args[1], std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    check(size > 0 && size <= (256 << 20), "area file");
    std::vector<unsigned char> data(static_cast<std::size_t>(size));
    input.seekg(0);
    check(bool(input.read(reinterpret_cast<char *>(data.data()), size)), "area payload");
    Engine physics(data.data(), data.size());
    std::vector<unsigned char>().swap(data);
    check(physics.spawn({std::stof(args[2]), std::stof(args[3]), std::stof(args[4])}), "recorded spawn");
    exercise(physics, 36, false);
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc == 1) synthetic();
        else if (argc == 5) recorded(argv);
        else throw std::invalid_argument("expected no arguments or area.bin x y z");
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Area physics failed: %s\n", error.what());
        return 1;
    }
}
