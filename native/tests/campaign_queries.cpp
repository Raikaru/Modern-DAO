// Public campaign queries require no game assets, engine headers or renderer.
#include "physics/queries.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace {
using namespace dao::collision;

void check(bool ok, const char *what)
{
    if (!ok) throw std::runtime_error(what);
}

void close(float actual, float expected, const char *what, float tolerance = .001f)
{
    if (std::abs(actual - expected) <= tolerance) return;
    std::fprintf(stderr, "%s expected %g got %g\n", what, expected, actual);
    throw std::runtime_error(what);
}

Shape box(Vec3 center, Vec3 half)
{
    Shape s;
    s.local.position = center;
    s.extents = half;
    s.mask = 0x20;
    return s;
}

Shape rounded(Vec3 center, float radius, float height = 0)
{
    Shape s;
    s.kind = height ? Kind::capsule : Kind::sphere;
    s.local.position = center;
    s.radius = radius;
    s.height = height;
    s.mask = 0x10;
    s.group = 4;
    return s;
}

BodyId add(World &w, const Shape &s, Vec3 p, BodyType type)
{
    Actor a;
    a.pose.position = p;
    a.shapes.push_back(s);
    BodyOptions options;
    options.type = type;
    return w.createBody(a, options);
}

void rays()
{
    Area area;
    auto &a = area.actors.emplace_back();
    a.objectId = 67;
    a.roomId = 42;
    a.soundMaterial = 19;
    a.actorGroup = 8;
    a.shapes.push_back(box({3, 0, 0}, {.5f, 1, 1}));
    a.shapes.push_back(box({1, 0, 0}, {.5f, 1, 1}));
    a.shapes.back().mask = 0x80000001;
    World world(area);
    auto dynamic = add(world, rounded({}, .25f), {2, 0, 0}, BodyType::dynamic);
    const Vec3 path{4, 0, 0};
    auto hits = raycastAll(world, {}, path);
    check(hits.size() == 3 && hits[0].info.shape == 1 && hits[1].info.body == dynamic &&
          hits[2].info.shape == 0, "sorted compound and dynamic hits");
    check(hits[0].objectId == 67 && hits[0].roomId == 42 && hits[0].soundMaterial == 19 &&
          hits[0].info.actorGroup == 8 && hits[0].info.hasUserData &&
          hits[0].mask == 0x80000001 && hits[0].info.body == 0, "actor metadata");
    close(hits[0].distance, .5f, "near box");
    close(hits[1].fraction, 1.75f / 4, "ball fraction");
    close(hits[1].normal.x, -1, "outward normal");
    check(!raycastClosest(world, {}, {.499f, 0, 0}), "finite segment");
    check(raycastClosest(world, {}, {.5f, 0, 0}).has_value(), "endpoint contact");
    check(!raycastClosest(world, {}, {}), "zero length ray");
    const auto afterBox = raycastClosest(world, {1, 0, 0}, path);
    const auto inside = raycastClosest(world, {2, 0, 0}, path);
    check(afterBox && afterBox->info.body == dynamic, "skip initial box");
    check(inside && inside->initialOverlap, "initial rounded overlap");

    QueryFilter f;
    f.groups = 1u << 5;
    f.include = 0x80000020;
    f.exclude = 1;
    hits = raycastAll(world, {}, path, f);
    check(hits.size() == 1 && hits[0].info.shape == 0, "simultaneous group and layer filters");
    f.include = 0;
    check(raycastAll(world, {}, path, f).empty(), "explicit empty layer set");
    f = {};
    f.statics = false;
    check(raycastAll(world, {}, path, f).size() == 1, "dynamic only");
    f.ignore = dynamic;
    check(!raycastClosest(world, {}, path, f), "ignore self");
    f = {};
    f.accept = [dynamic](const auto &info) { return info.body == dynamic; };
    world.setActorMetadata(dynamic, 10, 11, 12);
    world.setShapeMetadata(dynamic, 0, 55, 3.5f, true);
    auto live = raycastClosest(world, {}, path, f);
    check(live && live->objectId == 10 && live->info.soundMaterial == 12 &&
          live->info.material == 55 && live->info.emitter, "live metadata and predicate");
    auto pose = world.state(dynamic).pose;
    pose.position.x = 3000;
    world.setPose(dynamic, pose);
    check(!raycastClosest(world, {}, path, f), "changed pose");
    const auto longRay = rayDisplacement(world, {}, {5, 0, 0});
    const auto distant = raycastClosest(world, {}, longRay, f);
    check(bool(distant), "distant body");
    close(distant->distance, 2999.75f, "bounds of distant body");
    world.removeBody(dynamic);
    check(!raycastClosest(world, {}, longRay, f), "removed shape");
}

void capsuleRays()
{
    // A nearly axial ray meets the side at z = radius * tan(angle / 2).
    // Its local X coordinate changes very little over a long distance.
    constexpr float radius = .25f;
    for (float sine : {.002f, .005f, .008f}) {
        const float cosine = std::sqrt(1 - sine * sine);
        auto s = rounded({}, radius, 10);
        s.local.forward = {sine, 0, cosine};
        s.local.right = {0, 1, 0};
        s.local.up = {cosine, 0, -sine};
        Area area;
        area.actors.emplace_back().shapes.push_back(s);
        World w(area);
        const auto h = raycastClosest(w, {-radius,0,100}, {0,0,-200});
        check(h && h->kind == Kind::capsule && h->normal.x < -.99f, "nearly axial capsule hit");
        close(h->point.z, radius * sine / (1 + cosine), "nearly axial capsule distance");
        const auto end = raycastClosest(w, {5*sine,0,100}, {0,0,-200});
        check(end && end->normal.z > .99f, "capsule end sphere");
        close(end->point.z, 5*cosine + radius, "capsule end distance");
    }
}

void volumes()
{
    World w({});
    const auto ball = add(w, rounded({}, 1), {}, BodyType::kinematic);
    const auto cap = add(w, rounded({}, .5f, 2), {3, 0, 0}, BodyType::fixed);
    const Vec3 path{8, 0, 0};
    auto capsule = QueryShape::capsule({-3, 0, -.5f}, {-3, 0, .5f}, .25f);
    auto hits = sweep(w, capsule, path);
    check(hits.size() == 2 && hits[0].info.body == ball && hits[1].info.body == cap, "swept capsule");
    close(hits[0].distance, 1.75f, "sphere impact");
    close(hits[0].point.x, -1, "sphere contact point");
    close(hits[1].distance, 5.25f, "crossing capsule axes");
    auto sphere = QueryShape::sphere({1.1f, 0, 0}, .25f);
    hits = overlap(w, sphere);
    check(hits.size() == 1 && hits[0].initialOverlap, "sphere initial overlap");
    close(hits[0].penetration, .15f, "partial penetration");
    close(hits[0].normal.x, 1, "escape normal");
    check(sweep(w, sphere, path).front().initialOverlap, "sweep starts overlapped");
    check(overlap(w, QueryShape::sphere({.88f, .88f, 0}, .1f)).empty(), "reject AABB corner");
    QueryFilter f;
    check(!raycastClosest(w, {.95f, .95f, 2}, {0, 0, -4}, f), "ray misses curved surface");
    f.boundsOnly = true;
    const auto bounds = raycastClosest(w, {.95f, .95f, 2}, {0, 0, -4}, f);
    check(bool(bounds), "bounds-only hit");
    close(bounds->distance, 1, "bounds-only ray");

    Pose pose;
    pose.right = {0, 1, 0};
    pose.forward = {-1, 0, 0};
    pose.position = {5, 0, 0};
    auto obb = QueryShape::box(pose, {.25f, 1, .5f});
    hits = sweep(w, obb, {-5, 0, 0});
    check(hits.size() == 2 && hits[0].info.body == cap, "oriented box sweep");
    close(hits[0].distance, .5f, "oriented leading face");
    pose.position.x = 4.25f;
    check(overlap(w, QueryShape::box(pose, {.25f, 1, .5f})).size() == 1, "oriented box overlap");
    w.setShapeFilter(ball, 0, 31, 0x80000000, 7 | (1 << 6));
    f = {};
    f.groups = 0;
    check(overlap(w, sphere, f).empty(), "no active groups");
    f.groups = 1u << 31;
    f.include = 0x80000000;
    check(overlap(w, sphere, f).size() == 1 && !raycastClosest(w, {-2, 0, 0}, path, f),
          "disabled raycasts leave overlaps enabled");
    f.triggers = false;
    check(sweep(w, capsule, path, f).empty(), "ignore trigger");
    w.setShapeFilter(ball, 0, 31, 0x80000000, 1 << 14);
    check(overlap(w, sphere).empty() && !raycastClosest(w, {-2, 0, 0}, path, f), "disabled scene queries");
}

void convex()
{
    World w({});
    Mesh prism;
    for (float z : {-1.f, 1.f}) {
        for (int i = 0; i < 8; ++i) {
            const float t = .785398163f * i;
            prism.points.push_back({std::cos(t), std::sin(t), z});
        }
    }
    Shape s;
    s.kind = Kind::convex;
    s.mesh = w.addHull(prism);
    s.local.position = {0,0,2};
    const auto id = add(w, s, {5,0,0}, BodyType::kinematic);
    const auto ray = raycastClosest(w, {5,0,5}, {0,0,-4});
    check(ray && ray->info.body == id && ray->kind == Kind::convex, "16 vertex convex hull metadata");
    close(ray->distance, 2, "convex top");
    check(!raycastClosest(w, {5.9f,.9f,5}, {0,0,-4}), "convex clipped corner");
    Pose pose;
    pose.position = {5,0,5};
    auto cube = QueryShape::box(pose, {.2f,.2f,.2f});
    auto hits = sweep(w, cube, {0,0,-4});
    check(hits.size() == 1 && hits[0].kind == Kind::convex, "convex and box sweep");
    close(hits[0].distance, 1.8f, "convex box distance");
    const auto inside = overlap(w, QueryShape::sphere({5,0,2.9f}, .2f));
    check(inside.size() == 1 && inside.front().normal.z > .99f, "sphere inside convex");
    close(inside.front().penetration, .3f, "convex escape");
}

Area meshArea(float slope, bool wall)
{
    Area area;
    Mesh &m = area.meshes.emplace_back();
    m.points = {{-4,-4,-4*slope}, {4,-4,4*slope}, {4,4,4*slope}, {-4,4,-4*slope}};
    m.indices = {0,1,2, 0,2,3};
    if (wall) {
        m.points.insert(m.points.end(), {{2,-4,0}, {2,-4,4}, {2,4,4}, {2,4,0}});
        m.indices.insert(m.indices.end(), {4,5,6, 4,6,7});
    }
    Shape s;
    s.kind = Kind::mesh;
    s.mask = 0x20;
    area.actors.emplace_back().shapes.push_back(s);
    return area;
}

ControllerSettings character(Kind kind)
{
    ControllerSettings c;
    c.kind = kind;
    c.height = 1;
    c.radius = .25f;
    c.extents = {.25f, .25f, .75f};
    return c;
}

void stackedGround()
{
    auto area = meshArea(0, false);
    area.actors[0].pose.position.z = -64;
    auto &levels = area.actors.emplace_back().shapes;
    for (int z = -48; z < 48; ++z) levels.push_back(box({0,0,z-.125f}, {1,1,.125f}));
    area.actors.emplace_back().shapes.push_back(box({0,0,4.875f}, {1,1,.125f}));
    World world(area);
    const Vec3 start{.25f,0,64}, path{0,0,-128};
    const auto inside = add(world, rounded({}, .25f), start, BodyType::kinematic);
    const auto all = raycastAll(world, start, path);
    check(all.size() == 99 && all.front().initialOverlap && all.back().fraction == 1,
          "dense terrain includes initial and mesh endpoint");
    for (float z : {-65.f, -64.f, -42.5f, 0.f, 4.5f, 5.f, 64.f}) {
        const QueryHit *best = nullptr;
        for (const auto &h : all) {
            if (h.initialOverlap || h.normal.z <= 0) continue;
            if (!best || std::abs(h.point.z-z) < std::abs(best->point.z-z)) best = &h;
        }
        const auto hit = raycastGround(world, start, path, z);
        check(hit && best && hit->info.body == best->info.body && hit->info.shape == best->info.shape &&
              hit->face == best->face && hit->fraction == best->fraction, "nearest ground and stable ties");
    }
    const auto tie = raycastGround(world, start, path, 4.5f);
    check(tie && tie->point.z == 5 && tie->info.body == 1, "prefer earlier fraction then earlier body");
    QueryFilter filter;
    filter.ignore = inside;
    filter.accept = [](const ShapeInfo &info) { return info.body == 2; };
    const auto only = raycastGround(world, start, path, 0, filter);
    check(only && only->info.body == 2, "ground predicate and self exclusion");
    check(!raycastGround(world, {.25f,0,-60}, {0,0,120}, 0, filter), "undersides are not ground");
}

void movementSummaries()
{
    const World world(meshArea(0, true));
    for (const auto kind : {Kind::capsule, Kind::box}) {
        auto config = character(kind);
        for (bool recover : {false, true}) {
            config.recoverOverlaps = recover;
            for (float z : {.65f, .85f, 3.f}) {
                for (Vec3 delta : {Vec3{3,.5f,-2}, Vec3{0,0,-5}, Vec3{1,0,1}}) {
                    const auto reported = moveController(world, config, {0,0,z}, delta);
                    const auto summary = moveControllerSummary(world, config, {0,0,z}, delta);
                    check(summary.center.x == reported.center.x && summary.center.y == reported.center.y &&
                          summary.center.z == reported.center.z && summary.normal.x == reported.normal.x &&
                          summary.normal.y == reported.normal.y && summary.normal.z == reported.normal.z &&
                          summary.side == reported.side && summary.ceiling == reported.ceiling &&
                          summary.ground == reported.ground && summary.retried == reported.retried,
                          "summary matches full controller report");
                }
            }
        }
    }
}

void surfaces()
{
    const World w(meshArea(0, true));
    auto h = raycastClosest(w, {0,0,3}, {0,0,-3});
    check(h && h->face >= 0 && h->fraction == 1, "triangle endpoint");
    check(!raycastClosest(w, {0,0,-1}, {0,0,2}), "mesh back face");
    auto hits = sweep(w, QueryShape::sphere({0,0,2}, .5f), {0,0,-3});
    check(hits.size() == 1 && hits.front().face >= 0, "one hit per mesh");
    close(hits.front().distance, 1.5f, "triangle sweep");
    check(sweep(w, QueryShape::sphere({0,0,-2}, .5f), {0,0,3}).empty(), "one-sided triangle sweep");
    check(overlap(w, QueryShape::capsule({0,0,-1}, {0,0,1}, .25f)).size() == 1,
          "capsule crossing triangle");
    for (auto kind : {Kind::capsule, Kind::box}) {
        auto c = character(kind);
        c.skin = c.step = 0;
        const auto slide = moveController(w, c, {0,0,.75f}, {3,.5f,-1});
        check(slide.side && slide.ground, "floor and wall on same mesh");
        close(slide.center.x, 1.75f, "flush wall");
        close(slide.center.y, .5f, "slide along mesh");
    }
    World ramp(meshArea(.5f, false));
    auto c = character(Kind::capsule);
    const auto walk = moveController(ramp, c, {0,0,1}, {.5f,0,-3});
    check(walk.ground && walk.normal.z > .89f, "walkable slope");
    close(walk.center.z, .25f + .5f + .25f * std::sqrt(1.25f) + c.skin, "directional skin on incline");
    World steep(meshArea(2, false));
    const auto blocked = moveController(steep, c, {0,0,1.2f}, {.4f,0,-2});
    check(blocked.side && blocked.center.x < .1f, "steep incline blocks upward motion");
}

void movement(Kind kind)
{
    Area area;
    auto &s = area.actors.emplace_back().shapes;
    s.push_back(box({0,0,-.5f}, {8,8,.5f}));
    s.push_back(box({2,0,1.5f}, {.25f,4,1.5f}));
    s.push_back(box({-2,0,.125f}, {.75f,1,.125f}));
    s.push_back(box({0,3,2.05f}, {1,.5f,.25f}));
    World w(area);
    const auto c = character(kind);
    auto down = moveController(w, c, {0,0,4}, {0,0,-5});
    check(down.ground && !down.side && !down.ceiling && down.hits.size() == 1, "ground flags");
    close(down.center.z, .85f, "standing height");
    close(down.hits[0].direction.z, -1, "reported motion direction");
    close(down.hits[0].length, 5, "reported motion length");
    auto wall = moveController(w, c, down.center, {3,1,-5});
    check(wall.side && wall.ground && wall.hits.front().info.shape == 1, "wall hit report");
    check(wall.center.x > 1.39f && wall.center.x < 1.42f, "wall clearance");
    close(wall.center.y, 1, "wall slide");
    auto step = moveController(w, c, down.center, {-2,0,-5});
    check(step.ground && !step.side, "low step flags");
    close(step.center.z, 1.10f, "climb low step");
    auto ceiling = moveController(w, c, {0,3,.85f}, {0,0,3});
    check(ceiling.ceiling && !ceiling.ground, "upward displacement");
    close(ceiling.center.z, .95f, "ceiling clearance");
    auto retry = moveController(w, c, {0,3,.85f}, {.2f,0,-5});
    check(retry.ceiling && retry.ground, "step under ceiling");
    auto fall = moveController(w, c, {7.8f,0,.85f}, {1,0,-1});
    check(!fall.ground, "leave ledge");
    close(fall.center.z, -.15f, "specified gravity displacement");
    auto recover = moveController(w, c, {0,0,.65f}, {});
    check(recover.ground && recover.hits.front().initialOverlap, "recover penetration");
    close(recover.center.z, .85f, "resolved height");
    auto free = moveController(w, c, {0,0,5}, {.5f,1,2});
    close(free.center.z, 7, "free upward movement");
    close(free.center.y, 1, "free lateral movement");
    auto idle = moveController(w, c, down.center, {.0001f,0,0});
    check(idle.ground && idle.center.x == 0, "stationary ground probe and minimum motion");
    auto sideways = c;
    sideways.upAxis = 0;
    auto across = moveController(w, sideways, {4,0,1.5f}, {-4,0,0});
    check(across.ground && across.normal.x > .99f, "configurable up axis");
    close(across.center.x, kind == Kind::capsule ? 3.1f : 2.6f, "sideways clearance");
}

void controllers()
{
    World w({});
    Shape trigger = rounded({}, .25f, 1);
    trigger.local.forward = {0,0,1};
    trigger.local.up = {0,-1,0};
    trigger.flags = 7;
    const auto self = add(w, trigger, {}, BodyType::kinematic);
    const auto other = add(w, trigger, {2,0,0}, BodyType::kinematic);
    QueryFilter f;
    f.ignore = self;
    f.include = f.groups = 0x10;
    f.accept = [other](const ShapeInfo &info) { return info.body == other; };
    auto c = character(Kind::capsule);
    c.recoverOverlaps = false;
    auto m = moveController(w, c, {}, {3,0,0}, f);
    check(m.side && m.hits.front().info.body == other, "controller interaction");
    close(m.center.x, 1.4f, "controller clearance");
    w.setShapeFilter(other, 0, 4, 0, 7);
    close(moveController(w, c, {}, {3,0,0}, f).center.x, 3, "updated controller layers");
    w.setShapeFilter(other, 0, 4, 0x10, 7);
    w.setEnabled(other, false);
    close(moveController(w, c, {}, {3,0,0}, f).center.x, 3, "disabled controller");
}

void inclinedBoxes()
{
    // On a box the height of the support relative to the raised capsule
    // depends on radius and requested travel, even for the same gradient.
    // These adjacent grades straddle the original controller's step limit.
    struct Case {
        float grade, radius, distance;
        bool blocked;
    };
    constexpr Case cases[] = {
        {1.74f, .21f, .1f, false}, {1.75f, .21f, .1f, true},
        {1.85f, .15f, .1f, false}, {1.85f, .21f, .04f, false},
        {1.85f, .21f, .1f, true}, {2.f, .21f, .1f, true}
    };
    for (const auto [grade, radius, distance, blocked] : cases) {
        const float cosine = 1 / std::sqrt(1 + grade * grade);
        Shape ramp = box({0,0,-.25f/cosine}, {2,1,.25f});
        ramp.local.right = {cosine, 0, grade*cosine};
        ramp.local.up = {-grade*cosine, 0, cosine};
        World world({});
        const auto id = add(world, ramp, {}, BodyType::kinematic);
        // Turning the actor puts the child's uphill direction along Y.
        Pose pose;
        pose.right = {0,1,0};
        pose.forward = {-1,0,0};
        pose.position = {3,4,2};
        world.setKinematicTarget(id, pose);
        world.submit(dao::port::physics::maxStep);
        world.finish();
        auto c = ControllerSettings::campaign();
        c.height = .98f;
        c.radius = radius;
        const Vec3 start{3,4,2 + c.height/2 + radius/cosine + c.skin};
        const auto move = [&](float dx, float dy) {
            return moveController(world, c, start, {dx,dy,dao::port::physics::downMove});
        };
        const auto uphill = move(0, distance);
        check(uphill.ground && uphill.side == blocked && uphill.retried == blocked, "inclined box flags");
        close(uphill.center.y, start.y + (blocked ? 0 : distance), "inclined box travel");
        close(uphill.center.z, start.z + (blocked ? 0 : grade * distance), "inclined box elevation");
        if (grade != 2) continue;
        const auto glancing = move(-.1f,.1f);
        check(glancing.side && glancing.ground, "diagonal contact on steep box");
        close(glancing.center.x, start.x - .097621f, "slide across steep box");
        close(glancing.center.y, start.y - .002270f, "slide away from steep box");
        close(glancing.center.z, start.z - .004540f, "retain support on steep box");
    }
}

void overlappingBox()
{
    // The lower sphere starts .02 inside a square box top. At x = .27
    // it overlaps just one triangle and can still land on the other
    // along the diagonal x + y = 0. These starts were also checked with
    // the original campaign controller.
    World floor({});
    add(floor, box({0,0,-.5f}, {8,8,.5f}), {}, BodyType::fixed);
    auto c = ControllerSettings::campaign();
    c.radius = .21f;
    c.height = .98f;
    const auto drop = [&](float x) {
        return moveController(floor, c, {x,0,.68f}, {0,0,-1});
    };
    const auto hit = drop(.27f);
    check(hit.ground && !hit.side && !hit.ceiling, "second triangle supports capsule");
    const float radial = std::sqrt(c.radius*c.radius - .27f*.27f/2);
    close(hit.center.z, c.height/2 + c.skin + radial, "diagonal support height", .0001f);
    check(!drop(.1f).ground, "both triangles already overlapped");
    check(!drop(.3f).ground, "other triangle outside radius");
    const auto rising = moveController(floor, c, {.27f,0,.68f}, {0,0,1});
    check(!rising.ceiling && !rising.ground, "leave the overlap freely");
    close(rising.center.z, 1.68f, "separating motion");
}

void creatureSlides()
{
    // Two isolated oblique slides measured using the original controller.
    // The surface is x = 0 and the starting radial clearance is .05.
    Area room;
    room.actors.emplace_back().shapes.push_back(box({1,0,0}, {1,10,10}));
    World wall(room);
    auto c = ControllerSettings::campaign();
    c.height = 1;
    for (float radius : {.21f, .30f}) {
        c.radius = radius;
        const Vec3 start{-radius-.05f,0,0};
        const auto slide = moveController(wall, c, start, {.2f,.2f,-1});
        check(slide.side && !slide.ceiling, "oblique wall contact");
        close(slide.center.x - start.x, radius < .25f ? -.0045405f : -.0032240f, "away from wall", .00002f);
        close(slide.center.y, radius < .25f ? .1952432f : .1966684f, "along wall", .00002f);
    }

    // The lifted capsule's bottom is 0.113 below its original center.
    // Test adjacent ledge heights at the same shallow edge contact.
    const auto cap = dao::port::physics::creatureCapsule(0, 0, true);
    for (float top : {-.125f, -.10f}) {
        Area obstacle;
        obstacle.actors.emplace_back().shapes.push_back(box({1,0,top-1}, {1,10,1}));
        World cliff(obstacle);
        auto result = cliff.move(cap, {-.325f,0,0}, .125f, 0);
        check((top < -.113f && result.ground && !result.side) ||
              (top > -.113f && !result.ground && result.side), "capsule step height at an edge");
    }

    // A steep face and a level one meet at a ridge. At the common edge
    // the downward sweep should find stable support in either storage order.
    Area ridge = meshArea(0, false);
    auto &mesh = ridge.meshes.front();
    mesh.points = {{0,-1,0}, {0,1,0}, {-1,0,-3}, {1,0,0}};
    mesh.indices = {0,1,2, 1,0,3};
    c.radius = .25f;
    for (int pass = 0; pass < 2; ++pass) {
        World ledge(ridge);
        auto result = moveController(ledge, c, {-.13f,0,1}, {.01f,0,-2});
        check(result.ground && !result.retried && result.hits.back().faceNormal.z > .99f, "ridge support");
        std::rotate(mesh.indices.begin(), mesh.indices.begin()+3, mesh.indices.end());
    }
}

// Optional external control file from the existing area probe. Exercise
// both multi-hit and closest queries with the collision test's tolerance.
void controlRays(const char *areaFile, const char *controlFile)
{
    const World world(Area::load(areaFile));
    std::ifstream input(controlFile);
    std::string line;
    check(std::getline(input, line) && line.find("x,y,z,hit,distance,type") == 0, "ray controls");
    unsigned rays = 0, hits = 0, overMillimetre = 0, beyondTolerance = 0;
    float peak = 0;
    while (std::getline(input, line)) {
        Vec3 start{};
        int picked, type;
        float distance;
        check(std::sscanf(line.c_str(), "%f,%f,%f,%d,%f,%d", &start.x, &start.y, &start.z,
                          &picked, &distance, &type) == 6 && std::isfinite(distance), "ray control row");
        const Vec3 path{0, 0, -2048};
        const auto all = raycastAll(world, start, path);
        const auto closest = raycastClosest(world, start, path);
        ++rays;
        check(bool(closest) == bool(picked) && !all.empty() == bool(picked), "recorded hit status");
        if (!closest) continue;
        ++hits;
        check(int(closest->kind) == type && all[0].info.body == closest->info.body &&
              all[0].info.shape == closest->info.shape, "recorded shape type and nearest identity");
        const auto error = std::abs(closest->distance - distance);
        if (!(error <= .001f + 1.e-6f * distance)) {
            ++beyondTolerance;
            std::fprintf(stderr, "ray %u expected %.9g actual %.9g\n", rays, distance, closest->distance);
        }
        overMillimetre += error > .001f;
        peak = std::max(peak, error);
    }
    check(!input.bad() && rays == 1024, "control ray count");
    std::printf("rays=%u hits=%u over_001=%u max_error=%.9g beyond_tolerance=%u\n",
                rays, hits, overMillimetre, peak, beyondTolerance);
    check(!beyondTolerance, "recorded distance");
}

void invalid()
{
    World w({});
    const auto infinity = std::numeric_limits<float>::infinity();
    auto rejects = [](auto test) {
        try { test(); } catch (const std::invalid_argument &) { return true; }
        return false;
    };
    check(rejects([&]{ raycastAll(w, {}, {infinity,0,0}); }), "nonfinite ray");
    check(rejects([&]{ raycastGround(w, {}, {0,0,-1}, infinity); }), "nonfinite reference height");
    check(rejects([&]{ overlap(w, QueryShape::sphere({}, -1)); }), "negative radius");
    check(rejects([&]{ moveController(w, {}, {}, {}); }), "invalid controller");
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc == 3) {
            controlRays(argv[1], argv[2]);
            return 0;
        }
        if (argc != 1) return 2;
        rays();
        capsuleRays();
        volumes();
        convex();
        stackedGround();
        movementSummaries();
        surfaces();
        movement(Kind::capsule);
        movement(Kind::box);
        controllers();
        inclinedBoxes();
        overlappingBox();
        creatureSlides();
        invalid();
        std::puts("campaign ray, volume, controller and live filtering checks passed");
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Campaign query check failed. %s\n", e.what());
        return 1;
    }
}
