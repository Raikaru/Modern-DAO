#pragma once

// Shared by the optional Linux game recorder and standalone replay tools.
// Preserve the controller library's double-precision position until the
// selected replay backend converts it to its own coordinate type.
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <initializer_list>
#ifdef DAO_CONTROLLER_REFERENCE
#include <memory>
#include <vector>
#endif
#ifdef DAO_CONTROLLER_RECORD
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unordered_map>
#endif

namespace dao::bench::moves {

constexpr char header[] =
    "ns,scene,area,controller,provider,kind,x,y,z,radius,height,extentX,extentY,extentZ,"
    "up,skin,step,slope,dx,dy,dz,groups,hasMask,mask,minDistance,sharpness,endX,endY,endZ,"
    "flags,dynamicHit,controllerHit";

struct Position {
    double x{}, y{}, z{};
    bool valid() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }
};

struct Outcome {
    Position center;
    unsigned flags = 0;
};

struct Move {
    std::uint64_t ns = 0, area = 0;
    unsigned scene = 0, controller = 0;
    bool boxProvider = false;
    unsigned kind = 0; // SCtrlDesc uses 0 for a capsule and 1 for a box
    Position start;
    float radius = 0, height = 0, extentX = 0, extentY = 0, extentZ = 0;
    int up = 2;
    float skin = 0, step = 0, slope = 0;
    float dx = 0, dy = 0, dz = 0;
    unsigned groups = 0, hasMask = 0, mask = 0;
    float minDistance = 0, sharpness = 0;
    Outcome end;
    unsigned dynamicHit = 0, controllerHit = 0;

    bool valid() const
    {
        for (float v : {radius, height, extentX, extentY, extentZ, skin, step, slope, minDistance})
            if (!std::isfinite(v) || v < 0) return false;
        const bool geometry = kind == 0 ? radius > 0 && height > 0 :
                              kind == 1 && extentX > 0 && extentY > 0 && extentZ > 0;
        return geometry && start.valid() && end.center.valid() && up >= 0 && up < 3 && slope <= 1 &&
               std::isfinite(sharpness) && std::isfinite(dx*dx + dy*dy + dz*dz) &&
               hasMask <= 1 && (hasMask || !mask) && end.flags <= 7 && dynamicHit <= 1 && controllerHit <= 1;
    }
};

#ifdef DAO_CONTROLLER_REFERENCE
// Only linked in the optional SDK comparison executable.
class Reference {
    struct State;
    std::unique_ptr<State> state;
public:
    explicit Reference(const std::vector<unsigned char> &bytes);
    ~Reference();
    Outcome replay(const Move &move);
};
#endif

// Fingerprint the source area envelope across provider builds
// without writing area data or process addresses to the diagnostic log.
inline std::uint64_t areaTag(const void *bytes, size_t length)
{
    const auto *p = static_cast<const unsigned char *>(bytes);
    std::uint64_t hash = 14695981039346656037ull;
    for (size_t i = 0; i < length; ++i) hash = (hash ^ p[i]) * 1099511628211ull;
    return hash;
}

#ifdef DAO_CONTROLLER_RECORD
struct Recorder {
    struct Scene {
        unsigned id;
        std::uint64_t area;
    };
    struct Descriptor {
        const void *scene;
        unsigned id;
        int up;
        float slope, skin, step;
    };
    std::mutex mutex;
    std::unordered_map<const void *, Scene> scenes;
    std::unordered_map<const void *, Descriptor> controllers;
    unsigned nextScene = 1, nextController = 1;
    std::FILE *file = nullptr;
    bool failed = false;

    Recorder()
    {
        const auto *name = std::getenv("DAO_CONTROLLER_RECORD");
        if (!name || !*name) return;
        file = std::fopen(name, "wb");
        if (!file) {
            std::perror("Unable to open controller recording");
            return;
        }
        // Diagnostic sessions may be stopped before the game's normal
        // shutdown. Make every complete row available to the host.
        std::setvbuf(file, nullptr, _IOLBF, 0);
        std::fprintf(file, "%s\n", header);
    }
    ~Recorder() { if (file) std::fclose(file); }

    void write(const Move &m)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (failed) return;
        if (!m.valid()) {
            std::fprintf(stderr, "Controller recording skipped invalid move for controller %u\n", m.controller);
            return;
        }
        if (std::fprintf(file,
                "%llu,%u,%llu,%u,%s,%u,%.17g,%.17g,%.17g,%.9g,%.9g,%.9g,%.9g,%.9g,"
                "%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%u,%u,%u,%.9g,%.9g,%.17g,%.17g,%.17g,%u,%u,%u\n",
                static_cast<unsigned long long>(m.ns), m.scene, static_cast<unsigned long long>(m.area),
                m.controller, m.boxProvider ? "box3d" : "physx", m.kind, m.start.x, m.start.y, m.start.z,
                m.radius, m.height, m.extentX, m.extentY, m.extentZ, m.up, m.skin, m.step, m.slope,
                m.dx, m.dy, m.dz, m.groups, m.hasMask, m.mask, m.minDistance, m.sharpness,
                m.end.center.x, m.end.center.y, m.end.center.z, m.end.flags, m.dynamicHit, m.controllerHit) < 0) {
            failed = true;
            std::perror("Unable to write controller recording");
        }
    }
};

inline Recorder &recorder()
{
    static Recorder value;
    return value;
}

inline void loaded(const void *scene, const void *bytes, size_t length)
{
    auto &out = recorder();
    if (!out.file) return;
    const auto tag = areaTag(bytes, length);
    std::lock_guard<std::mutex> lock(out.mutex);
    out.scenes[scene] = {out.nextScene++, tag};
}

inline void created(const void *scene, const void *key, int up, float slope, float skin, float step)
{
    auto &out = recorder();
    if (!out.file || !key) return;
    std::lock_guard<std::mutex> lock(out.mutex);
    if (!out.scenes.count(scene)) out.scenes[scene] = {out.nextScene++, 0};
    out.controllers[key] = {scene, out.nextController++, up, slope, skin, step};
}

inline void removed(const void *key)
{
    auto &out = recorder();
    if (!out.file) return;
    std::lock_guard<std::mutex> lock(out.mutex);
    out.controllers.erase(key);
}

inline void stepOffset(const void *key, float step)
{
    auto &out = recorder();
    if (!out.file) return;
    std::lock_guard<std::mutex> lock(out.mutex);
    auto it = out.controllers.find(key);
    if (it != out.controllers.end()) it->second.step = step;
}

// Callbacks can invoke a nested move. Keep its observations separate.
class Capture {
    inline static thread_local Capture *active = nullptr;
    Capture *previous = nullptr;
    Move move;

public:
    template<class Vector>
    Capture(const void *key, bool loaded, const Vector &delta, unsigned groups, float minimum,
            float sharpness, const unsigned *mask)
    {
        auto &out = recorder();
        if (!out.file) return;
        std::lock_guard<std::mutex> lock(out.mutex);
        const auto it = out.controllers.find(key);
        if (it == out.controllers.end()) return;
        const auto &desc = it->second;
        const auto &scene = out.scenes.at(desc.scene);
        const auto time = std::chrono::steady_clock::now().time_since_epoch();
        move.ns = std::chrono::duration_cast<std::chrono::nanoseconds>(time).count();
        move.scene = scene.id;
        move.area = loaded ? scene.area : 0;
        move.controller = desc.id;
#ifdef DAO_ENGINE_BOX3D
        move.boxProvider = true;
#endif
        move.up = desc.up;
        move.skin = desc.skin;
        move.slope = desc.slope;
        move.step = desc.step;
        move.dx = delta.x;
        move.dy = delta.y;
        move.dz = delta.z;
        move.groups = groups;
        move.hasMask = mask != nullptr;
        move.mask = mask ? *mask : 0;
        move.minDistance = minimum;
        move.sharpness = sharpness;
        previous = active;
        active = this;
    }

    Capture(const Capture &) = delete;
    Capture &operator=(const Capture &) = delete;
    ~Capture() { if (active == this) active = previous; }
    explicit operator bool() const { return active == this; }

    template<class Vector>
    void capsule(const Vector &p, float radius, float height)
    {
        move.start = {p.x, p.y, p.z};
        move.radius = radius;
        move.height = height;
    }

    template<class Vector, class Extents>
    void box(const Vector &p, const Extents &half)
    {
        move.kind = 1;
        move.start = {p.x, p.y, p.z};
        move.extentX = half.x;
        move.extentY = half.y;
        move.extentZ = half.z;
    }

    static void dynamicHit() { if (active) active->move.dynamicHit = 1; }
    static void controllerHit() { if (active) active->move.controllerHit = 1; }

    template<class Vector>
    void finish(const Vector &position, unsigned flags)
    {
        move.end = {{position.x, position.y, position.z}, flags};
        recorder().write(move);
        active = previous;
    }
};
#endif
} // namespace dao::bench::moves
