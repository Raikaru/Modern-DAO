#include "simd.h"
#include "physics/world.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
using namespace dao::collision;
using namespace dao::vita;

void check(bool ok, const char *reason)
{
    if (!ok) throw std::runtime_error(reason);
}

// One box platform and one triangle platform, both with top faces at z = 0.
Area platforms()
{
    Area area;
    area.meshes.push_back({{{0, -4, 0}, {6, -4, 0}, {6, 4, 0}, {0, 4, 0}}, {0, 1, 2, 0, 2, 3}});
    auto &box = area.actors.emplace_back().shapes.emplace_back();
    box.local.position = {-3, 0, -.5f};
    box.extents = {3, 4, .5f};
    box.mask = 0x20;
    auto &mesh = area.actors.emplace_back().shapes.emplace_back();
    mesh.kind = Kind::mesh;
    mesh.mask = 0x20;
    return area;
}

struct Trace {
    std::vector<float> values;
    unsigned boxContacts = 0, meshContacts = 0;

    void append(Vec3 v)
    {
        values.insert(values.end(), {v.x, v.y, v.z});
    }
};

Trace simulate(bool request)
{
    selectNeon(request);
    check(usingNeon() == (request && neonAvailable()), "unexpected solver selection");
    check(!neonCalls(), "selection must reset the call count");

    World world(platforms());
    constexpr float dt = 1.f / 60.f;
    world.configure(dt, 1, false);
    std::vector<BodyId> bodies;
    for (float x : {-3.f, 3.f}) {
        for (int i = 0; i < 12; ++i) {
            Actor actor;
            auto &shape = actor.shapes.emplace_back();
            shape.group = 1;
            shape.mask = 2;
            shape.kind = i % 2 ? Kind::box : Kind::sphere;
            shape.extents = {.23f, .22f, .25f};
            shape.radius = .24f;
            actor.pose.position = {x + 1.5f * (i % 3 - 1), 1.25f * (i / 3 - 1.5f), .8f + .035f * i};
            BodyOptions options;
            options.type = BodyType::dynamic;
            options.allowSleep = false;
            options.velocity = {.15f, -.1f, 0};
            options.angularVelocity = {.25f, .5f, .05f * i};
            bodies.push_back(world.createBody(actor, options));
        }
    }

    Trace trace;
    for (int step = 0; step < 60; ++step) {
        world.submit(dt);
        check(world.finish() == 1, "unexpected substep count");
        for (BodyId body : bodies) {
            const auto state = world.state(body);
            check(state.position.z > 0, "fell through a platform");
            trace.append(state.position);
            trace.append(state.pose.right);
            trace.append(state.pose.forward);
            trace.append(state.pose.up);
            trace.append(state.velocity);
            trace.append(state.angularVelocity);
        }
        trace.values.push_back(float(world.events().size()));
        for (const auto &event : world.events()) {
            if (event.a.body == 0 || event.b.body == 0) ++trace.boxContacts;
            if (event.a.body == 1 || event.b.body == 1) ++trace.meshContacts;
            trace.values.insert(trace.values.end(),
                                {float(event.a.body), float(event.b.body), float(event.type), event.impulse});
            trace.append(event.point);
            trace.append(event.normal);
        }
    }
    check(trace.boxContacts && trace.meshContacts, "missing box or mesh contacts");
    check((neonCalls() > 0) == usingNeon(), "solver did not use the selected path");
    for (float value : trace.values) check(std::isfinite(value), "non-finite body or contact value");
    return trace;
}
} // namespace

int main()
{
    try {
        const auto scalar = simulate(false);
        const auto selected = simulate(true);
        std::printf("neon=%d calls=%llu box=%u mesh=%u samples=%zu\n", int(usingNeon()),
                    static_cast<unsigned long long>(neonCalls()), selected.boxContacts,
                    selected.meshContacts, selected.values.size());
        check(scalar.values == selected.values, "body or contact trace diverged");
        selectNeon(false);
        check(!usingNeon() && !neonCalls(), "failed to restore scalar solver");
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Solver comparison failed: %s\n", error.what());
        return 1;
    }
}
