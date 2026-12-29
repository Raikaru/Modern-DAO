// Optional campaign diagnostic. It runs in separate launches from the timing tests.
#include "box3d_audit.h"
#include "physics/world.h"
#include <NxPhysics.h>
#include "Physics/PhysicsUserRecord.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace dao::collision::audit {
namespace {
using Actors = std::unordered_set<const NxActor *>;
constexpr float range = 2048.f;

struct Result {
    const NxShape *shape = nullptr;
    float distance = range;

    void update(const NxRaycastHit &hit)
    {
        if (hit.distance <= distance) {
            shape = hit.shape;
            distance = hit.distance;
        }
    }
};

struct Totals {
    unsigned compared = 0, hitMismatch = 0, bothHit = 0, distanceMismatch = 0;
    unsigned typeMismatch = 0, metadataMismatch = 0;
    float maxError = 0;

    void add(const Result &ref, const std::optional<Hit> &hit)
    {
        ++compared;
        if (bool(hit) != bool(ref.shape)) {
            ++hitMismatch;
            return;
        }
        if (!hit) return;
        ++bothHit;
        const float error = std::abs(hit->distance - ref.distance);
        maxError = std::max(maxError, error);
        distanceMismatch += !(error <= .001f + .000001f * ref.distance);
        typeMismatch += int(hit->kind) != int(ref.shape->getType());
        auto *actor = &ref.shape->getActor();
        metadataMismatch += unsigned(hit->objectId) != Physics::GetActorObjectId(actor) ||
                            hit->roomId != Physics::GetActorRoomId(actor) ||
                            hit->soundMaterial != Physics::GetActorSoundMaterial(actor) ||
                            hit->mask != ref.shape->getGroupsMask().bits0;
    }

    void report(const char *query, long long start, long long end, unsigned errors, unsigned truncated) const
    {
        std::fprintf(stderr, "box3d rays %s start=%lld end=%lld compared=%u truncated=%u both_hit=%u "
                             "different_hit=%u different_kind=%u different_distance=%u max_error=%.8g "
                             "different_metadata=%u errors=%u\n",
                     query, start, end, compared, truncated, bothHit, hitMismatch, typeMismatch,
                     distanceMismatch, maxError, metadataMismatch, errors);
    }
};

struct Mirror {
    World world;
    Actors actors;
    Mirror(const Area &area, NxActor *const *begin, unsigned count)
        : world(area), actors(begin, begin + count) {}
};

// The live scene can include unrelated static scenery. Inspect only actors
// from the same binary collection that supplied the Box3D world.
struct Nearest final : NxUserRaycastReport {
    const Actors &actors;
    unsigned include, exclude, groups;
    Result any, masked;
    Nearest(const Actors &a, float length, unsigned in, unsigned out, unsigned active)
        : actors(a), include(in), exclude(out), groups(active)
    {
        any.distance = masked.distance = length;
    }
    bool onHit(const NxRaycastHit &hit) override
    {
        if (!hit.shape || !(hit.distance >= 0.f) || !actors.count(&hit.shape->getActor()))
            return true;
        any.update(hit);
        const auto bits = hit.shape->getGroupsMask().bits0;
        const unsigned group = hit.shape->getGroup();
        if (group < 32 && (groups & (1u << group)) && (bits & include) && !(bits & exclude))
            masked.update(hit);
        return true;
    }
};

// Keep only aggregate counts. Separate completed time slices allow the
// benchmark to exclude starting areas, loading and post-measurement play.
struct Window {
    Totals all, filtered, previousAll, previousFiltered;
    unsigned errors = 0, truncated = 0;
    long long begin = 0, last = 0;

    void flush()
    {
        if (!begin) return;
        all.report("all", begin, last, errors, truncated);
        filtered.report("filtered", begin, last, errors, truncated);
        previousAll.report("previous_all", begin, last, errors, truncated);
        previousFiltered.report("previous_filtered", begin, last, errors, truncated);
        *this = {};
    }
    void next()
    {
        const long long ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        if (ns - begin >= 250000000) flush();
        if (!begin) begin = ns;
        last = ns;
    }
};

struct State {
    std::mutex lock;
    Window window;
    std::unordered_map<NxScene *, std::unique_ptr<Mirror>> scenes;
};
State &state()
{
    static State registry;
    return registry;
}

bool enabled()
{
    static const bool on = [] {
        const char *s = std::getenv("DAO_BOX3D_AUDIT");
        return s && !std::strcmp(s, "1");
    }();
    return on;
}
} // namespace

void attach(NxScene *scene, const void *bytes, std::size_t size, NxActor *const *actors, unsigned count) noexcept
{
    if (!enabled() || !scene || !count || !actors) return;
    try {
        auto &s = state();
        std::lock_guard<std::mutex> lock(s.lock);
        auto area = Area::decode(bytes, size);
        auto m = std::make_unique<Mirror>(area, actors, count);
        std::fprintf(stderr, "box3d open actors=%zu live=%zu shapes=%zu meshes=%zu\n",
                     area.actors.size(), m->actors.size(), m->world.shapeCount(), area.meshes.size());
        s.scenes[scene] = std::move(m);
    } catch (...) {
        std::fprintf(stderr, "box3d unsupported static collection\n");
    }
}

void release(NxScene *scene, const NxActor *removed) noexcept
{
    if (!enabled()) return;
    auto &s = state();
    std::lock_guard<std::mutex> lock(s.lock);
    const auto it = s.scenes.find(scene);
    if (it == s.scenes.end()) return;
    const auto &m = *it->second;
    // A single removal also invalidates the immutable snapshot.
    if (removed && !m.actors.count(removed)) return;
    s.window.flush();
    std::fprintf(stderr, "box3d close shapes=%zu partial_unload=%d\n", m.world.shapeCount(), int(removed != nullptr));
    s.scenes.erase(it);
}

void observe(NxScene *scene, const NxRay &ray, float distance, unsigned include,
             unsigned exclude, unsigned groups) noexcept
{
    if (!enabled()) return;
    auto &s = state();
    std::lock_guard<std::mutex> lock(s.lock);
    const auto it = s.scenes.find(scene);
    if (it == s.scenes.end()) return;
    auto &m = *it->second;
    auto &w = s.window;
    w.next();
    const auto &o = ray.orig;
    const auto &d = ray.dir;
    if (!o.isFinite() || !d.isFinite() || !(distance > 0.f) ||
        std::abs(d.magnitudeSquared() - 1.f) > .0001f) {
        ++w.errors;
        return;
    }
    // Replay the same geometry on both sides before gameplay masks are
    // applied. Cap infinite rays to a common finite length in the replay.
    const float length = std::min(distance, range);
    w.truncated += distance > range;
    try {
        Nearest ref(m.actors, length, include, exclude, groups);
        scene->raycastAllShapes(ray, ref, NX_STATIC_SHAPES, 0xffffffff, length);
        const Vec3 start{o.x, o.y, o.z}, delta{d.x * length, d.y * length, d.z * length};
        std::optional<Hit> original, originalFiltered;
        const auto hit = m.world.campaignRay(start, delta, std::nullopt, &original);
        const auto filtered = m.world.campaignRay(start, delta, RayLayers{include, exclude, groups},
                                                  &originalFiltered);
        w.previousAll.add(ref.any, original);
        w.previousFiltered.add(ref.masked, originalFiltered);
        w.all.add(ref.any, hit);
        w.filtered.add(ref.masked, filtered);
    } catch (...) {
        ++w.errors;
    }
}
} // namespace dao::collision::audit
