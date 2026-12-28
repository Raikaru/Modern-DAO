// No game installation, saved characters, renderer or vendor library is needed.
#include "physics/world.h"
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::collision;
namespace config = dao::port::physics;

void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}
void close(float value, float expected, float tolerance, const char *why)
{
    if (std::abs(value - expected) <= tolerance) return;
    std::fprintf(stderr, "%s expected %g got %g\n", why, expected, value);
    throw std::runtime_error(why);
}

Shape box(Vec3 position, Vec3 halfSize, unsigned mask = 0x20)
{
    Shape shape;
    shape.local.position = position;
    shape.extents = halfSize;
    shape.mask = mask;
    return shape;
}

Area floor()
{
    Area area;
    auto &actor = area.actors.emplace_back();
    actor.objectId = 71;
    actor.roomId = 4;
    actor.soundMaterial = 9;
    actor.shapes.push_back(box({0, 0, -.5f}, {10, 10, .5f}));
    return area;
}

void primitives()
{
    auto area = floor();
    auto &shapes = area.actors.front().shapes;
    shapes.push_back(box({0, 0, 2}, {1, 1, .5f}, 0x80000000));
    Shape ball;
    ball.local.position = {3, 0, 2};
    ball.kind = Kind::sphere;
    ball.radius = .5f;
    ball.mask = 0x20;
    shapes.push_back(ball);
    Shape cap = ball;
    cap.kind = Kind::capsule;
    cap.height = 3;
    cap.local.position.x = -3;
    shapes.push_back(cap);
    World w(area);
    check(w.shapeCount() == 4, "logical shape count");
    auto solid = w.ray({0, 0, 4}, {0, 0, -5});
    auto pass = w.ray({0, 0, 4}, {0, 0, -5}, true);
    check(solid && pass && solid->kind == Kind::box && solid->mask == 0x80000000, "shape mask");
    close(solid->distance, 1.5f, .0001f, "box query");
    close(pass->distance, 4.f, .0001f, "creature filter");
    check(pass->roomId == 4 && pass->objectId == 71 && pass->soundMaterial == 9, "actor metadata");
    check(!w.ray({0, 0, 4}, {0, 0, -1}), "finite length ray");
    const auto sphere = w.ray({3, 0, 4}, {0, 0, -3});
    const auto capsule = w.ray({-3, 1, 4}, {0, 0, -3});
    check(sphere && sphere->kind == Kind::sphere && capsule && capsule->kind == Kind::capsule,
          "sphere and capsule");
    close(sphere->distance, 1.5f, .0001f, "sphere query");
    close(capsule->distance, 1.5f, .0001f, "capsule query");
}

void walk()
{
    const auto cap = config::creatureCapsule(1.6f, .35f, true);
    close(cap.radius, .21f, .00001f, "party radius");
    close(cap.height, .98f, .00001f, "party cylinder");
    close(cap.centerAboveFeet, .8f, .00001f, "party center");
    const auto min = config::creatureCapsule(.7f, .1f, true);
    close(min.centerAboveFeet, .713f, .00001f, "party minimum");

    auto area = floor();
    auto &shapes = area.actors.front().shapes;
    shapes.push_back(box({2, 0, 1.5f}, {.25f, 4, 1.5f})); // wall
    shapes.push_back(box({-2, 0, .125f}, {.75f, 1, .125f})); // low step
    shapes.push_back(box({0, 3, 2.05f}, {1, .5f, .25f})); // ceiling
    World world(area);
    Motion ground = world.move(cap, {0, 0, 1.2f}, 0, 0);
    check(ground.ground && !ground.side && !ground.retried, "ground flags");
    close(ground.center.z, cap.centerAboveFeet, .001f, "ground height");
    auto slide = world.move(cap, ground.center, 2.5f, 1);
    check(slide.side && slide.ground, "wall contact");
    check(slide.center.x > 1.38f && slide.center.x < 1.55f && slide.center.y > .9f, "wall slide");
    auto step = world.move(cap, ground.center, -1.8f, 0);
    check(step.ground && !step.side, "step flags");
    close(step.center.z, cap.centerAboveFeet + .25f, .001f, "step height");
    auto low = world.move(cap, {0, 3, .8f}, .125f, 0);
    check(low.retried && low.ground, "low ceiling retry");
    close(low.center.x, .125f, .001f, "ceiling progress");
    close(low.center.z, .8f, .001f, "ceiling clearance");
    auto edge = world.move(cap, {9.8f, 0, .8f}, .8f, 0);
    check(!edge.ground && edge.center.z < 0, "ledge");
}

void ramp()
{
    Area area;
    area.meshes.push_back({{{-2,-2,-1}, {2,-2,1}, {2,2,1}, {-2,2,-1}}, {0,1,2,0,2,3}});
    Shape s;
    s.kind = Kind::mesh;
    s.mask = 0x20;
    area.actors.emplace_back().shapes.push_back(s);
    World world(area);
    auto floor = world.ray({.5f,0,3}, {0,0,-5});
    check(floor && floor->kind == Kind::mesh && floor->normal.z > .89f, "ramp normal");
    close(floor->point.z, .25f, .0001f, "ramp ray");
    check(!world.ray({0,0,-2}, {0,0,3}), "back face");
    const auto cap = config::creatureCapsule(1.6f, .35f, true);
    auto result = world.move(cap, {0,0,1.25f}, .5f, 0);
    check(result.ground && !result.side, "ramp contact");
    close(result.center.z, .25f + .49f + .1f + .21f * std::sqrt(1.25f), .001f, "walkable ramp");
    area.meshes[0].indices[0] = 4;
    try {
        World invalid(area);
        throw std::runtime_error("accepted bad index");
    } catch (const std::invalid_argument &) {}
}

void drop()
{
    World w(floor());
    Shape ball;
    ball.kind = Kind::sphere;
    ball.radius = .5f;
    ball.group = 1;
    auto body = w.spawn(ball, {0, 0, 4}, {});
    ball.group = 4;
    const auto ignored = w.spawn(ball, {2, 0, 4}, {});
    float carry = 0;
    for (int i = 0; i < 360; ++i) {
        check(dao::port::simulation::run(w, 1.f/60, false, false, carry, [] {}, [] {}), "step");
        check(w.finish() == unsigned(i % 2), "fixed timing");
        if (i == 1) close(w.state(body).velocity.z, config::gravity / 30, .0001f, "gravity");
    }
    close(w.state(body).position.z, .5f - 2 * config::collisionSkin, .01f, "contact inset");
    check(w.state(ignored).position.z < -10, "disabled collision pair");
    w.configure(1.f/60, 2, false);
    w.submit(3.f/60);
    check(w.finish() == 2, "substep limit");
    w.submit(.001f);
    check(w.finish() == 1, "pending step");
    w.configure(config::maxStep, 1, true);
    w.submit(.001f);
    check(w.finish() == 1, "variable step");
}
} // namespace

int main()
{
    try {
        primitives();
        walk();
        ramp();
        drop();
        std::puts("collision filters, primitives, slope, wall, step, ceiling, ledge and rigid bodies passed");
    } catch (const std::exception &e) {
        std::fprintf(stderr, "World check failed. %s\n", e.what());
        return 1;
    }
}
