// Exercises the same world used by campaign queries and simulation. No
// proprietary library, game files or graphics device are required.
#include "physics/world.h"
#include "physics/body_slots.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
using namespace dao::collision;
constexpr float dt = 1.f / 60;

void check(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

void close(float actual, float expected, float tolerance, const char *message)
{
    if (std::abs(actual - expected) <= tolerance) return;
    std::fprintf(stderr, "%s expected %g, got %g\n", message, expected, actual);
    throw std::runtime_error(message);
}

Shape box(Vec3 extents, unsigned group)
{
    Shape shape;
    shape.extents = extents;
    shape.group = group;
    shape.mask = 1u << group;
    return shape;
}

Actor at(Vec3 position, const Shape &shape)
{
    Actor actor;
    actor.pose.position = position;
    actor.shapes.push_back(shape);
    return actor;
}

BodyOptions movable(BodyType type = BodyType::dynamic)
{
    BodyOptions options;
    options.type = type;
    options.gravityScale = 0;
    options.mass = 2;
    return options;
}

void tick(World &world, int count = 1)
{
    for (int i = 0; i < count; ++i) world.submit(dt);
}

const CollisionEvent &oneEvent(const World &world, EventType type)
{
    check(world.events().size() == 1, "single logical event");
    check(world.events().front().type == type, "event phase");
    return world.events().front();
}

void collections()
{
    Area area;
    area.meshes.push_back({{{-1,-1,0}, {1,-1,0}, {1,1,0}, {-1,1,0}}, {0,1,2,0,2,3}});
    Shape mesh;
    mesh.kind = Kind::mesh;
    mesh.local.position = {0, 2, 1};
    mesh.material = 41;
    mesh.mask = 1u << 5;
    Actor actor = at({3, 0, 0}, mesh);
    actor.pose.right = {0, 1, 0};
    actor.pose.forward = {-1, 0, 0};
    actor.objectId = 45;
    actor.shapes.push_back(box({.4f, .2f, .1f}, 5));
    actor.shapes.back().local.position.x = 3;
    area.actors.push_back(actor);
    World world(area);
    const auto floor = world.ray({1, 0, 4}, {0, 0, -6});
    check(floor && floor->info.body == 0 && floor->info.shape == 0 && floor->info.material == 41,
          "posed mesh hit and shape metadata");
    close(floor->point.z, 1, .0001f, "local mesh translation");
    const auto other = world.ray({3, 3, 4}, {0, 0, -6});
    check(other && other->info.body == 0 && other->info.shape == 1 && other->objectId == 45,
          "one body for both static shapes");

    for (auto &p : area.meshes.front().points) p.z = 1;
    area.actors.front().pose.position.x = 13;
    const auto ids = world.addArea(area);
    check(ids.size() == 1 && world.actor(ids[0]).shapes.front().mesh == 1, "area mesh rebasing");
    const auto second = world.campaignRay({11, 0, 4}, {0, 0, -6});
    check(second && second->info.body == ids[0], "appended mesh instance");
    close(second->point.z, 2, .0001f, "different appended geometry");
    world.setActorMetadata(ids[0], 51, 2, 83);
    world.setShapeMetadata(ids[0], 0, 9, 6.5f, true);
    const auto updated = world.ray({11, 0, 4}, {0, 0, -6});
    check(updated && updated->roomId == 2 && updated->objectId == 51 && updated->soundMaterial == 83 &&
          updated->info.material == 9 && updated->info.volume == 6.5f && updated->info.emitter,
          "metadata updates on existing surfaces");
    world.setShapeFilter(ids[0], 0, 5, 0x20, 1u << 6);
    check(!world.ray({11, 0, 4}, {0, 0, -6}), "disable ray on a single shape");
    world.removeBody(ids[0]);
    check(!world.hasBody(ids[0]) && world.shapeCount() == 2, "remove static actor");
    mesh.mesh = world.addMesh(area.meshes.front());
    const auto live = world.createBody(at({20, 0, 0}, mesh));
    check(live != ids[0] && world.ray({20, 2, 4}, {0, 0, -6})->info.body == live,
          "runtime mesh and stable actor IDs");

    const auto oldCount = world.shapeCount();
    area.actors.push_back(at({}, box({}, 1)));
    bool failed = false;
    try { world.addArea(area); } catch (const std::invalid_argument &) { failed = true; }
    check(failed && world.shapeCount() == oldCount, "invalid area rolls back earlier actors");
}

void reloads()
{
    World world({});
    Area area;
    area.meshes.push_back({{{-1, -1, 0}, {1, -1, 0}, {0, 1, 0}}, {0, 1, 2}});
    Shape mesh;
    mesh.kind = Kind::mesh;
    area.actors.push_back(at({}, mesh));
    area.actors.push_back(at({3, 0, 0}, mesh));
    BodyId previous = noBody;
    Shape expired;
    for (int cycle = 0; cycle < 64; ++cycle) {
        const auto ids = world.addArea(area);
        const auto active = world.actor(ids[0]).shapes[0];
        check(detail::slotIndex(ids[0]) < 2 && detail::slotIndex(ids[1]) < 2 &&
              detail::slotIndex(active.mesh) == 0, "level reload reuses body and mesh slots");
        if (cycle) {
            check(!world.hasBody(previous) && previous != ids[0] && previous != ids[1],
                  "released body cannot resolve to a new actor");
            bool rejected = false;
            try { world.state(previous); } catch (const std::out_of_range &) { rejected = true; }
            check(rejected, "stale body state rejected");
            rejected = false;
            try { world.createBody(at({}, expired)); } catch (const std::invalid_argument &) { rejected = true; }
            check(rejected, "stale mesh registration rejected");
        }
        world.removeBody(ids[0]);
        world.setShapeGeometry(ids[1], 0, active);
        const auto hit = world.ray({3, 0, 2}, {0, 0, -4});
        check(hit && hit->info.body == ids[1], "surviving instance retains the mesh");
        const auto copy = world.createBody(at({6, 0, 0}, active));
        world.removeBody(ids[1]);
        const auto copyHit = world.ray({6, 0, 2}, {0, 0, -4});
        check(copyHit && copyHit->info.body == copy, "mesh lifetime follows the final shape");
        const auto sensor = world.createBody(at({9, 0, 0}, box({.1f, .1f, .1f}, 3)));
        world.setTriggers(sensor, {active});
        previous = copy;
        expired = active;
        world.removeBody(copy);
        world.setTriggers(sensor, {active});
        check(world.shapeInfo(sensor, 1).kind == Kind::mesh, "sensor replacement retains area mesh");
        world.removeBody(sensor);
    }
    mesh.mesh = world.addMesh(area.meshes[0]);
    const auto runtime = world.createBody(at({}, mesh));
    world.removeBody(runtime);
    const auto restored = world.createBody(at({}, mesh));
    check(world.hasBody(restored), "explicit registration survives removal of its last body");
}

void hullsAndAttachedTriggers()
{
    World world({});
    world.configure(dt, 1, false);
    Mesh prism;
    for (float z : {-.5f, .5f})
        for (int i = 0; i < 8; ++i) {
            const float angle = .785398163f * i;
            prism.points.push_back({std::cos(angle), std::sin(angle), z});
        }
    Shape shape;
    shape.kind = Kind::convex;
    shape.mesh = world.addHull(prism);
    shape.local.position = {1, 0, 0};
    shape.group = 1;
    auto options = movable();
    options.mass = 0;
    auto actor = at({0, 0, 2}, shape);
    const auto body = world.createBody(actor, options);
    close(world.state(body).mass, 2 * std::sqrt(2.f), .001f, "convex prism volume");
    check(world.contains(body, 0, {1, 0, 2}) && !world.contains(body, 0, {1.95f, .95f, 2}),
          "point respects the convex faces");
    check(world.contains(body, 0, {1, 0, 2.6f}, .11f), "radius reaches the actual surface");
    const auto hit = world.ray({1, 0, 4}, {0, 0, -4});
    check(hit && hit->kind == Kind::convex && hit->info.body == body, "convex primitive ray");
    close(hit->point.z, 2.5f, .0001f, "convex top");
    auto visitor = at({4, 0, 2}, box({.1f, .1f, .1f}, 4));
    const auto id = world.createBody(visitor, movable(BodyType::kinematic));
    auto sensor = box({.2f, .2f, .2f}, 3);
    sensor.local.position = {4, 0, 0};
    world.setTriggers(body, {sensor});
    tick(world);
    const auto &event = oneEvent(world, EventType::triggerEnter);
    check(event.a.body == body && event.a.shape == 1 && event.b.body == id,
          "trigger follows original shapes on the same actor");
    close(world.state(body).mass, 2 * std::sqrt(2.f), .001f, "appended sensors have no mass");
    sensor.local.position.x = -3;
    world.setTriggers(body, {sensor, sensor});
    tick(world);
    oneEvent(world, EventType::triggerLeave);
    check(world.shapeCount() == 4 && world.shapeInfo(body, 0).kind == Kind::convex, "trigger replacement");
    world.setTriggers(body, {});
    check(world.shapeCount() == 2 && world.actor(body).shapes.size() == 1, "remove appended triggers");
    const auto floor = world.createBody(at({0, 0, -.5f}, box({4, 4, .5f}, 5)));
    world.setVelocity(body, {0, 0, -4});
    bool impact = false;
    for (int i = 0; i < 60; ++i) {
        tick(world);
        for (const auto &e : world.events())
            impact |= e.type == EventType::contactBegin && e.b.body == floor && e.impulse > 0;
    }
    check(impact && world.state(body).position.z > 0, "simulated convex hull contacts");
    prism.points.resize(8);
    bool failed = false;
    try { world.addHull(prism); } catch (const std::invalid_argument &) { failed = true; }
    check(failed, "reject a coplanar solid");
}

void compound()
{
    World world({});
    world.configure(dt, 2, false);
    auto part = box({.25f, .25f, .25f}, 1);
    part.local.position.x = -1;
    auto actor = at({0, 0, 4}, part);
    part.local.position.x = 1;
    actor.shapes.push_back(part);
    auto options = movable();
    options.mass = 0;
    options.density = 8;
    options.asleep = true;
    const auto id = world.createBody(actor, options);
    check(world.state(id).asleep, "initial sleep");
    close(world.state(id).mass, 2, .0001f, "compound density uses each exterior once");
    world.impulse(id, {0, 2, 0}, Vec3{1, 0, 4});
    check(!world.state(id).asleep, "impulse wakes body");
    close(world.state(id).velocity.y, 1, .0001f, "linear impulse");
    check(world.state(id).angularVelocity.z > .9f, "off-center impact produces spin");
    tick(world, 30);
    const auto state = world.state(id);
    close(state.position.y, .5f, .001f, "compound translation");
    check(state.pose.right.y > .3f, "compound rotation");
    const auto struck = world.ray({state.pose.right.x, state.position.y + state.pose.right.y, 7},
                                  {0, 0, -6});
    check(struck && struck->info.body == id && struck->info.shape == 1, "rotating child geometry");
    world.setAsleep(id, true);
    check(world.state(id).asleep, "explicit sleep");
    world.angularImpulse(id, {0, 0, -1});
    check(world.state(id).angularVelocity.z < 0, "angular impulse");
    world.setVelocity(id, {});
    world.force(id, {120, 0, 0});
    world.torque(id, {0, 0, 60});
    tick(world);
    close(world.state(id).velocity.x, 1, .0001f, "force integrated for one step");
    check(world.state(id).angularVelocity.z > 0, "applied torque");

    world.setBodyType(id, BodyType::kinematic);
    Pose target;
    target.position = {8, -3, 1};
    target.right = {0, 1, 0};
    target.forward = {-1, 0, 0};
    world.setKinematicTarget(id, target);
    world.submit(dt / 2);
    check(world.finish() == 0 && world.state(id).position.x < 1, "deferred kinematic target");
    world.submit(dt / 2);
    tick(world, 3);
    close(world.state(id).position.x, 8, .0001f, "target held after update");
    close(world.actor(id).pose.right.y, 1, .0001f, "target rotation");
    check(world.shapeInfo(id, 1).type == BodyType::kinematic, "live query body type");
    world.setEnabled(id, false);
    check(!world.ray({8, -2, 4}, {0, 0, -6}) && !world.state(id).enabled, "disabled body absent");
    world.setEnabled(id, true);
    world.setBodyType(id, BodyType::fixed);
    check(world.ray({8, -2, 4}, {0, 0, -6})->info.type == BodyType::fixed, "fixed actor still visible");
    world.setBodyType(id, BodyType::dynamic);
    close(world.state(id).mass, 2, .0001f, "mass restored after body type changes");
}

void selfTriggerFilter()
{
    World world({});
    world.configure(dt, 3, false);
    auto sensor = box({1, 1, 1}, 3);
    sensor.flags = 7;
    const auto a = world.createBody(at({}, sensor));
    const auto b = world.createBody(at({}, box({.2f, .2f, .2f}, 4)), movable(BodyType::kinematic));
    world.setActorMetadata(a, 42, 0, 0);
    world.setActorMetadata(b, 42, 0, 0);
    tick(world);
    oneEvent(world, EventType::triggerEnter);
    world.setSelfTriggerEvents(false);
    tick(world);
    oneEvent(world, EventType::triggerLeave);
    tick(world);
    check(world.events().empty(), "self-overlap suppressed");
    check(world.ray({0, 0, 2}, {0, 0, -4}).has_value(), "sensors still queryable");
    world.setActorMetadata(b, 43, 0, 0);
    tick(world);
    oneEvent(world, EventType::triggerEnter);
    for (const int unknown : {-1, 0}) {
        world.setActorMetadata(a, unknown, 0, 0);
        world.setActorMetadata(b, unknown, 0, 0);
        tick(world);
        oneEvent(world, EventType::triggerStay);
    }
    world.setSelfTriggerEvents(true);
    world.setActorMetadata(a, 42, 0, 0);
    world.setActorMetadata(b, 42, 0, 0);
    tick(world);
    oneEvent(world, EventType::triggerStay);
}

void triggerFilterOwners()
{
    World world({});
    world.configure(dt, 1, false);
    world.setSelfTriggerEvents(false);
    auto trigger = box({1, 1, 1}, 3);
    trigger.flags = 7;
    auto sensor = at({}, trigger);
    sensor.objectId = 26;
    const auto a = world.createBody(sensor);
    auto solid = at({}, box({.2f, .2f, .2f}, 4));
    solid.objectId = -26;
    const auto b = world.createBody(solid, movable(BodyType::kinematic));
    tick(world);
    oneEvent(world, EventType::triggerEnter);
    world.setActorMetadata(a, -26, 0, 0);
    tick(world);
    oneEvent(world, EventType::triggerLeave);
    world.setActorMetadata(a, 26, 0, 0);
    world.setActorMetadata(b, 26, 0, 0);
    tick(world);
    check(world.events().empty(), "same-owner trigger at positive ID");
    world.setBodyType(b, BodyType::dynamic);
    tick(world);
    check(world.events().empty(), "same-owner dynamic visitor remains suppressed");
    world.setBodyType(b, BodyType::kinematic);
    world.setShapeFilter(a, 0, 3, 1u << 3, 1u << 12);
    tick(world);
    const auto &overlap = oneEvent(world, EventType::contactBegin);
    check(overlap.impulse == 0, "disabled-response overlaps remain ordinary contacts");
    world.setShapeFilter(a, 0, 3, 1u << 3, 0);
    tick(world);
    oneEvent(world, EventType::contactEnd);
    world.setBodyType(b, BodyType::dynamic);
    tick(world);
    oneEvent(world, EventType::contactBegin);

    World scenery({});
    scenery.setSelfTriggerEvents(false);
    sensor.shapes.front().hasUserData = false;
    scenery.createBody(sensor);
    solid.objectId = sensor.objectId;
    scenery.createBody(solid, movable(BodyType::kinematic));
    scenery.configure(dt, 1, false);
    tick(scenery);
    oneEvent(scenery, EventType::triggerEnter);
}

void triggers()
{
    World world({});
    world.configure(dt, 3, false);
    auto sensor = box({1, 1, 1}, 3);
    sensor.flags = 7;
    auto trigger = at({}, sensor);
    trigger.objectId = 42;
    const auto a = world.createBody(trigger);
    auto options = movable(BodyType::kinematic);
    options.actorGroup = 4;
    const auto b = world.createBody(at({2, 0, 0}, box({.2f, .2f, .2f}, 4)), options);
    tick(world);
    check(world.events().empty(), "no distant trigger");
    world.setKinematicTarget(b, Pose{});
    tick(world);
    const auto &enter = oneEvent(world, EventType::triggerEnter);
    check(enter.a.body == a && enter.a.objectId == 42 && enter.b.body == b && enter.b.actorGroup == 4,
          "sensor identity and actor group");
    world.setActorMetadata(b, 67, 21, 4);
    world.setShapeMetadata(b, 0, 33, .75f, true);
    tick(world);
    const auto &stay = oneEvent(world, EventType::triggerStay);
    check(stay.b.objectId == 67 && stay.b.roomId == 21 && stay.b.soundMaterial == 4 &&
          stay.b.material == 33 && stay.b.volume == .75f && stay.b.emitter && stay.impulse == 0,
          "staying trigger refreshes metadata");
    world.setPairCollision(b, a, false);
    tick(world);
    oneEvent(world, EventType::triggerLeave);
    world.setPairCollision(a, b, true);
    world.submit(dt * 2);
    check(world.events().size() == 2 && world.events()[0].type == EventType::triggerEnter &&
          world.events()[1].type == EventType::triggerStay, "substep events preserved");
    world.setShapeFilter(b, 0, 31, 0x80000000, 0);
    tick(world);
    oneEvent(world, EventType::triggerLeave);
    world.setGroupCollision(31, 3, true);
    tick(world);
    check(oneEvent(world, EventType::triggerEnter).b.group == 31, "live high group bit");
    world.setActorFilter(b, 11, 1);
    tick(world);
    oneEvent(world, EventType::triggerLeave);
    world.setActorFilter(b, 11, 0);
    tick(world);
    check(oneEvent(world, EventType::triggerEnter).b.actorGroup == 11, "actor filter update");
    world.removeBody(b);
    tick(world);
    check(oneEvent(world, EventType::triggerLeave).b.body == b, "removed visitor snapshot");

    auto resized = box({.25f, .25f, .25f}, 11);
    resized.local.position.x = 1;
    world.setShapeGeometry(a, 0, resized);
    const auto changed = world.ray({1, 0, 2}, {0, 0, -3});
    check(changed && changed->info.body == a && changed->info.group == 3 &&
          changed->info.flags == 7 && !world.ray({0, 0, 2}, {0, 0, -3}), "resize preserves trigger identity");
    world.setShapeGeometry(a, 0, sensor);
    world.setShapeFilter(a, 0, 3, 8, 1);
    world.createBody(at({}, box({.2f, .2f, .2f}, 4)), options);
    tick(world);
    oneEvent(world, EventType::triggerEnter);
    tick(world);
    check(world.events().empty(), "unrequested trigger stay suppressed");
    world.setShapeFilter(a, 0, 3, 8, 0);
    tick(world);
    check(world.events().empty(), "sensor changed to solid");
    world.setShapeFilter(a, 0, 3, 8, 7);
    tick(world);
    oneEvent(world, EventType::triggerEnter);
}

void triggerOwnership()
{
    auto sensor = [](Kind kind, unsigned group) {
        auto shape = box({.25f, .25f, .25f}, group);
        shape.kind = kind;
        shape.radius = .25f;
        shape.height = 1;
        shape.flags = 7;
        return at({}, shape);
    };
    const Kind kinds[] = {Kind::sphere, Kind::box, Kind::capsule};
    for (auto a : kinds) for (auto b : kinds) for (bool reverse : {false, true}) {
        World world({});
        world.configure(dt, 1, false);
        const auto options = movable(BodyType::kinematic);
        const auto left = sensor(a, 3), right = sensor(b, 4);
        // The first shape is older despite its recycled, higher body ID.
        world.removeBody(world.createBody(left, options));
        const auto first = world.createBody(reverse ? right : left, options);
        const auto second = world.createBody(reverse ? left : right, options);
        check(first > second, "recycled trigger handle");
        const auto owner = (reverse ? b <= a : a <= b) ? first : second;
        tick(world);
        check(oneEvent(world, EventType::triggerEnter).a.body == owner, "trigger pair owner");
        world.setShapeGeometry(first, 0, (reverse ? right : left).shapes.front());
        tick(world);
        check(oneEvent(world, EventType::triggerStay).a.body == owner, "rebuilt trigger keeps ownership");
        world.removeBody(owner);
        tick(world);
        check(oneEvent(world, EventType::triggerLeave).a.body == owner, "single trigger pair leave");
    }

    // An appended shape is younger than an existing trigger on a newer
    // actor. The younger sensor's flags must not expand the owner's mask.
    World world({});
    world.configure(dt, 1, false);
    const auto options = movable(BodyType::kinematic);
    const auto parent = world.createBody(at({}, box({.25f, .25f, .25f}, 1)), options);
    auto older = sensor(Kind::box, 4);
    older.shapes.front().flags = 4; // stay only
    const auto owner = world.createBody(older, options);
    world.setTriggers(parent, sensor(Kind::box, 3).shapes);
    tick(world);
    check(world.events().empty(), "unrequested enter suppressed for two sensors");
    tick(world);
    check(oneEvent(world, EventType::triggerStay).a.body == owner, "appended shape creation order");
}

void triggerMotion()
{
    World world({});
    constexpr float step = dao::port::physics::maxStep;
    world.configure(step, 2, false);
    auto capsule = box({}, 4);
    capsule.kind = Kind::capsule;
    capsule.radius = .25f;
    capsule.height = 1;
    capsule.flags = 7;
    const auto options = movable(BodyType::kinematic);
    const auto creature = world.createBody(at({}, capsule), options);
    const auto trap = world.createBody(at({.6f, 0, 0}, box({.25f, .5f, .5f}, 8)), options);
    Pose target;
    target.position.x = .35f;
    world.setKinematicTarget(trap, target);
    world.submit(2 * step);
    check(world.events().size() == 2, "trigger enter and stay on successive substeps");
    const auto &enter = world.events()[0], &stay = world.events()[1];
    check(enter.type == EventType::triggerEnter && enter.a.body == creature && enter.b.body == trap &&
          stay.type == EventType::triggerStay, "solid visitor and trigger motion phases");
    close(enter.motionB.position.x, .35f, .0001f, "trigger enter position");
    close(enter.motionB.velocity.x, -.25f / step, .0001f, "trigger enter velocity");
    close(stay.motionB.velocity.x, 0, .0001f, "trigger stay after kinematic target");
    close(world.state(trap).velocity.x, 0, .0001f, "finished kinematic motion");
    target.position.x = 1.5f;
    world.setKinematicTarget(trap, target);
    world.submit(step);
    const auto &leave = oneEvent(world, EventType::triggerLeave);
    close(leave.motionB.velocity.x, 1.15f / step, .0001f, "trigger leave velocity");
}

void shapeResponseFlags()
{
    for (const unsigned flags : {1u << 5, 1u << 12}) {
        World world({});
        world.configure(dt, 1, false);
        auto floor = box({2, 2, .25f}, 5);
        floor.flags = flags;
        const auto surface = world.createBody(at({0, 0, -.25f}, floor));
        auto moving = movable();
        moving.velocity.z = -3;
        const auto id = world.createBody(at({0, 0, .6f}, box({.2f, .2f, .2f}, 1)), moving);
        tick(world, 25);
        const auto z = world.state(id).position.z;
        if (flags == (1u << 5))
            check(z > .1f, "feature indices preserve contact response");
        else
            check(z < -.5f, "disabled response permits passage");
        const auto hit = world.ray({1, 0, 1}, {0, 0, -2});
        check(hit && hit->info.body == surface, "response flags leave surface queries enabled");
    }
}

void compoundMaterials()
{
    auto left = box({.75f, .75f, .5f}, 5), right = left;
    left.local.position = {-1, 0, -.5f};
    right.local.position = {1, 0, -.5f};
    left.material = 1;
    right.material = 2;
    Shape ball;
    ball.kind = Kind::sphere;
    ball.radius = .25f;
    ball.group = 1;
    auto options = movable();
    options.velocity = {0, 0, -6};
    // Reference impacts at 6 m/s, with a ball restitution of .5 on
    // adjacent surfaces with coefficients .2 and .8.
    struct Sample { CombineMode mode; float low, high; };
    const Sample samples[] = {{CombineMode::average, 2.1f, 3.9f}, {CombineMode::minimum, 1.2f, 3.f},
                              {CombineMode::multiply, .6f, 2.4f}, {CombineMode::maximum, 3.f, 4.8f}};
    for (const auto &sample : samples) {
        World world({});
        world.configure(dt, 1, false);
        left.surface = SurfaceMaterial{.5f, .2f, CombineMode::average, sample.mode};
        right.surface = SurfaceMaterial{.5f, .8f, CombineMode::average, sample.mode};
        auto floor = at({}, left);
        floor.shapes.push_back(right);
        const auto id = world.createBody(floor);
        world.setShapeMetadata(id, 1, UINT32_MAX, 1, false);
        auto resized = box({.7f, .75f, .5f}, 5);
        resized.local = left.local;
        world.setShapeGeometry(id, 0, resized);
        const auto a = world.createBody(at({-1, 0, .75f}, ball), options);
        const auto b = world.createBody(at({1, 0, .75f}, ball), options);
        tick(world, 10);
        close(world.state(a).velocity.z, sample.low, .001f, "first child restitution");
        close(world.state(b).velocity.z, sample.high, .001f, "second child restitution");
        check(world.shapeInfo(id, 1).material == UINT32_MAX, "material index uses all 32 bits");
    }

    World world({});
    world.configure(dt, 1, false);
    left.surface = SurfaceMaterial{0, 0, CombineMode::minimum};
    right.surface = SurfaceMaterial{1, 0, CombineMode::maximum};
    left.skin = right.skin = ball.skin = 0;
    auto floor = at({}, left);
    floor.shapes.push_back(right);
    world.createBody(floor);
    options.gravityScale = 1;
    options.velocity = {0, 1, 0};
    options.fixedRotation = true;
    const auto smooth = world.createBody(at({-1, 0, .25f}, ball), options);
    const auto rough = world.createBody(at({1, 0, .25f}, ball), options);
    tick(world, 20);
    close(world.state(smooth).velocity.y, 1, .001f, "smooth child allows sliding");
    close(world.state(rough).velocity.y, 0, .001f, "rough child stops motion");
}

void contacts()
{
    World world({});
    world.configure(dt, 1, false);
    const auto ground = world.createBody(at({0, 0, -.5f}, box({4, 4, .5f}, 5)));
    Shape ball;
    ball.kind = Kind::sphere;
    ball.radius = .5f;
    ball.group = 1;
    auto options = movable();
    options.gravityScale = 1;
    const auto id = world.createBody(at({0, 0, 2}, ball), options);
    bool began = false, stayed = false, ended = false;
    for (int i = 0; i < 300; ++i) {
        tick(world);
        for (const auto &event : world.events()) {
            check(event.a.body == ground && event.b.body == id && event.normal.z > .95f,
                  "consistent contact direction");
            if (event.type == EventType::contactBegin && event.impulse > 1) {
                began = true;
                close(event.point.z, 0, .12f, "impact point");
            }
            stayed |= event.type == EventType::contactStay;
            ended |= event.type == EventType::contactEnd;
        }
    }
    check(began && stayed && ended && world.state(id).asleep, "bounce, renewed contact and automatic sleep");
    world.setPairCollision(ground, id, false);
    tick(world);
    oneEvent(world, EventType::contactEnd);
    world.setPairCollision(id, ground, true);
    tick(world);
    oneEvent(world, EventType::contactBegin);
    world.setGroupCollision(5, 1, false);
    tick(world);
    oneEvent(world, EventType::contactEnd);
    tick(world, 60);
    check(world.state(id).position.z < -1, "live group filter removes contact response");

    world.setGroupCollision(1, 5, true);
    world.setActorFilter(id, 6, 2);
    Pose pose;
    pose.position.z = .2f;
    world.setPose(id, pose);
    tick(world);
    const auto &nonSolid = oneEvent(world, EventType::contactBegin);
    check(nonSolid.impulse == 0 && world.state(id).velocity.z < 0, "response-free contact event");
    world.setActorFilter(id, 6, 0);
    world.setPose(id, pose);
    world.setVelocity(id, {});
    tick(world, 60);
    check(world.state(id).position.z > .35f, "restored physical surface");
}

void kinematicSteps()
{
    World world({});
    world.configure(dt, 1, false);
    const auto floor = world.createBody(at({0, 0, -.5f}, box({4, 4, .5f}, 5)));
    const auto shape = box({.25f, .25f, .25f}, 1);
    const auto start = at({0, 0, .15f}, shape);
    const auto actor = world.createBody(start, movable(BodyType::kinematic));
    tick(world);
    check(world.events().empty(), "kinematic pair has no physical response");

    // Exercise both ways the final dynamic body can leave the simulation.
    for (bool remove : {false, true}) {
        world.setPose(actor, start.pose);
        world.setBodyType(actor, BodyType::dynamic);
        tick(world);
        const auto &begin = oneEvent(world, EventType::contactBegin);
        check(begin.a.body == floor && begin.b.body == actor, "first dynamic contact");
        if (remove) world.removeBody(actor);
        else world.setBodyType(actor, BodyType::kinematic);
        tick(world);
        const auto &end = oneEvent(world, EventType::contactEnd);
        check(end.a.body == floor && end.b.body == actor, "last dynamic contact ended");
        tick(world);
        check(world.events().empty(), "contact end emitted only once");
    }

    const auto mover = world.createBody(at({0, 0, 1}, shape), movable(BodyType::kinematic));
    Pose target;
    target.position = {1, 1, 1};
    world.setEnabled(mover, false);
    world.setKinematicTarget(mover, target);
    tick(world);
    close(world.actor(mover).pose.position.x, 0, .0001f, "disabled target held");
    world.setEnabled(mover, true);
    tick(world);
    close(world.actor(mover).pose.position.x, 1, .0001f, "target resumed");
    world.setVelocity(mover, {0, 3, 0});
    tick(world);
    close(world.actor(mover).pose.position.y, 1 + 3 * dt, .0001f, "free kinematic translation");
}

void motionReadback()
{
    World world({});
    world.configure(dt, 1, false);
    auto shape = box({.1f, .1f, .1f}, 2);
    auto options = movable(BodyType::kinematic);
    options.enabled = false;
    // A slightly non-unit input survives validation but gets normalized
    // when converted into a Box3D rotation.
    auto actor = at({0, 0, 2}, shape);
    actor.pose.right.x = 1.001f;
    const auto a = world.createBody(actor, options);
    auto exact = [&](BodyId id) {
        const auto reference = world.state(id).pose;
        static_assert(sizeof(Pose) == 12 * sizeof(float));
        check(std::memcmp(&world.actor(id).pose, &reference, sizeof(Pose)) == 0, "stale kinematic pose");
    };
    tick(world);
    exact(a);
    auto moved = actor.pose;
    moved.position = {3, 2, 1};
    moved.forward.y = .999f;
    world.setPose(a, moved);
    tick(world, 2);
    exact(a);
    world.setEnabled(a, true);
    world.setVelocity(a, {.5f, 0, .2f}, {0, 0, 1});
    for (int i = 0; i < 10; ++i) {
        tick(world);
        exact(a);
    }
    world.setAsleep(a, true);
    tick(world, 2);
    exact(a);
    world.setKinematicTarget(a, moved);
    world.setVelocity(a, {-1, 0, 0});
    tick(world);
    exact(a);
    world.setBodyType(a, BodyType::fixed);
    world.setPose(a, actor.pose);
    world.setBodyType(a, BodyType::kinematic);
    tick(world);
    exact(a);
    const auto b = world.createBody(actor, options);
    world.removeBody(a);
    const auto c = world.createBody(at({0, 5, 4}, shape), movable(BodyType::kinematic));
    world.setPose(b, moved);
    world.setKinematicTarget(c, actor.pose);
    tick(world);
    exact(b);
    exact(c);
}

void movingContacts()
{
    World world({});
    world.configure(dt, 1, false);
    world.setGroupCollision(1, 1, true);
    Shape ball;
    ball.kind = Kind::sphere;
    ball.radius = .25f;
    ball.skin = 0;
    ball.group = 1;
    auto options = movable();
    options.restitution = 0;
    const auto a = world.createBody(at({-1, 0, 0}, ball), options);
    const auto b = world.createBody(at({}, ball), options);
    world.impulse(a, {6, 0, 0});
    bool contacted = false;
    for (int i = 0; i < 25; ++i) {
        tick(world);
        for (const auto &event : world.events())
            contacted |= event.type == EventType::contactBegin && event.a.body == a &&
                         event.b.body == b && event.normal.x > .99f && event.impulse > 0;
    }
    check(contacted && world.state(b).velocity.x > 1, "moving bodies transfer momentum");
    close(world.state(a).velocity.x + world.state(b).velocity.x, 3, .001f, "conservation of momentum");

    world.setBodyType(a, BodyType::kinematic);
    Pose target;
    target.position.x = -1;
    world.setPose(a, target);
    world.setPose(b, {});
    world.setVelocity(b, {});
    for (int i = 0; i < 20; ++i) {
        target.position.x += .05f;
        world.setKinematicTarget(a, target);
        tick(world);
    }
    close(world.state(a).position.x, 0, .001f, "contact preserves kinematic target");
    check(world.state(b).position.x > .45f && world.state(b).velocity.x > 2.5f,
          "kinematic surface pushes dynamic body");
}

void joints()
{
    World world({});
    world.configure(dt, 1, false);
    const auto shape = box({.2f, .2f, .2f}, 1);
    const auto a = world.createBody(at({0, 0, 0}, shape), movable());
    const auto b = world.createBody(at({0, 0, -1}, shape), movable());
    JointOptions anchored;
    anchored.b = a;
    const auto anchor = world.createJoint(anchored);
    JointOptions joint;
    joint.a = a;
    joint.b = b;
    joint.localA.position.z = -.5f;
    joint.localB.position.z = .5f;
    joint.type = JointType::spherical;
    joint.cone = .4f;
    joint.limit = true;
    joint.lower = -.3f;
    joint.upper = .3f;
    const auto shoulder = world.createJoint(joint);
    world.impulse(b, {3, 0, 0});
    world.angularImpulse(b, {0, 0, .25f});
    tick(world, 90);
    const auto link = world.state(b);
    close(world.state(a).position.x, 0, .01f, "fixed world anchor");
    close(link.position.x + .5f * link.pose.up.x, 0, .02f, "spherical anchor coincidence");
    check(link.pose.up.z >= std::cos(.42f) && link.pose.right.x > .8f, "cone and twist limits");
    world.removeJoint(shoulder);
    check(!world.hasJoint(shoulder) && world.hasJoint(anchor), "remove only the requested joint");

    Pose rest;
    rest.position.z = -1;
    world.setPose(b, rest);
    world.setVelocity(b, {});
    joint.type = JointType::revolute;
    const auto elbow = world.createJoint(joint);
    check(elbow != shoulder && !world.hasJoint(shoulder), "joint IDs remain invalid after replacement");
    world.angularImpulse(b, {0, 0, 1});
    tick(world, 60);
    check(std::abs(world.state(b).pose.right.y) <= .32f, "hinge limit");
    world.removeJoint(elbow);
    world.setPose(b, rest);
    world.setVelocity(b, {});
    joint.type = JointType::prismatic;
    const auto slider = world.createJoint(joint);
    world.impulse(b, {4, 0, 3});
    tick(world, 60);
    close(world.state(b).position.z, -1, .01f, "slider axis lock");
    check(std::abs(world.state(b).position.x) <= .31f, "slider stop");
    world.removeJoint(slider);
    joint.type = JointType::distance;
    joint.localA = joint.localB = {};
    joint.limit = false;
    joint.length = 1.5f;
    const auto rope = world.createJoint(joint);
    tick(world, 120);
    const auto p = world.state(b).position;
    close(std::sqrt(p.x*p.x + p.y*p.y + p.z*p.z), joint.length, .02f, "distance joint");
    world.removeBody(a);
    check(!world.hasJoint(rope) && !world.hasJoint(anchor), "discard joints attached to removed actor");

    world.setPose(b, Pose{});
    world.setVelocity(b, {});
    anchored.b = b;
    anchored.maxForce = 1;
    const auto brittle = world.createJoint(anchored);
    world.impulse(b, {5, 0, 0});
    tick(world);
    check(!world.hasJoint(brittle) && world.brokenJoints().size() == 1 &&
          world.brokenJoints().front() == brittle, "breakable joint reports once");
    tick(world);
    check(world.brokenJoints().empty(), "break event expires");
}

void advancedJoints()
{
    World world({});
    world.configure(dt, 1, false);
    auto shape = box({.2f, .2f, .2f}, 1);
    const auto kinematic = movable(BodyType::kinematic);
    const auto a = world.createBody(at({}, shape), kinematic);
    const auto b = world.createBody(at({}, shape), kinematic);
    JointOptions d6;
    d6.a = a;
    d6.b = b;
    d6.type = JointType::motion;
    d6.linear[0].motion = d6.linear[1].motion = JointMotion::locked;
    d6.linear[2].motion = JointMotion::limited;
    d6.linear[2].lower = -.5f;
    d6.linear[2].upper = .5f;
    d6.angular[0].motion = d6.angular[1].motion = JointMotion::locked;
    d6.angular[2].motion = JointMotion::limited;
    d6.angular[2].lower = -.2f;
    d6.angular[2].upper = .3f;
    auto joint = world.createJoint(d6);
    tick(world);
    world.setBodyType(b, BodyType::dynamic);
    world.impulse(b, {1, 0, 3});
    world.angularImpulse(b, {1, 0, .5f});
    tick(world, 90);
    const auto state = world.state(b);
    close(state.position.x, 0, .001f, "D6 transverse motion lock");
    close(state.position.z, .5f, .01f, "D6 travel limit");
    close(state.pose.up.z, 1, .001f, "D6 swing lock");
    close(state.pose.right.y, std::sin(.3f), .01f, "D6 twist limit");
    check(world.hasJoint(joint), "live joint after kinematic to dynamic transition");

    world.removeJoint(joint);
    auto &drive = d6.linear[2];
    drive.position = -.2f;
    drive.spring = 100;
    drive.damping = 30;
    drive.maxForce = 10;
    joint = world.createJoint(d6);
    tick(world, 150);
    close(world.state(b).position.z, -.2f, .01f, "D6 position drive");
    world.removeJoint(joint);
    d6.maxForce = 1;
    joint = world.createJoint(d6);
    world.impulse(b, {0, 0, 2});
    tick(world);
    check(!world.hasJoint(joint) && world.brokenJoints().size() == 1 &&
          world.brokenJoints().front() == joint, "D6 drive break threshold");

    world.setBodyType(a, BodyType::dynamic);
    Pose rest;
    rest.position = {-1, 0, -1};
    world.setPose(a, rest);
    rest.position.x = 1;
    world.setPose(b, rest);
    world.setVelocity(a, {});
    world.setVelocity(b, {});
    JointOptions pulley;
    pulley.type = JointType::pulley;
    pulley.a = a;
    pulley.b = b;
    pulley.pulleyA = {-1, 0, 0};
    pulley.pulleyB = {1, 0, 0};
    pulley.length = 3;
    pulley.ratio = 2;
    pulley.rigid = true;
    joint = world.createJoint(pulley);
    world.impulse(a, {0, 0, -2});
    tick(world, 30);
    const auto zA = world.state(a).position.z;
    const auto zB = world.state(b).position.z;
    check(zA < -1.1f && zB > -.9f, "pulley transmits tension");
    close(-zA - 2 * zB, 3, .01f, "pulley conserves weighted span length");
    world.removeJoint(joint);
}

void coupledJoints()
{
    World world({});
    world.configure(dt, 1, false);
    const auto id = world.createBody(at({}, box({.2f, .2f, .2f}, 1)), movable());
    JointOptions d6;
    d6.b = id;
    d6.type = JointType::motion;
    for (int i = 0; i < 2; ++i) {
        d6.linear[i].motion = JointMotion::limited;
        d6.linear[i].lower = -.5f;
        d6.linear[i].upper = .5f;
        d6.angular[i].motion = JointMotion::limited;
        d6.angular[i].lower = -.4f;
        d6.angular[i].upper = .4f;
    }
    auto joint = world.createJoint(d6);
    world.impulse(id, {4, 4, 2});
    world.angularImpulse(id, {.2f, .2f, 0});
    tick(world, 60);
    const auto state = world.state(id);
    close(std::hypot(state.position.x, state.position.y), .5f, .01f, "D6 radial translation stop");
    close(state.position.z, 1, .01f, "D6 unrestricted axial travel");
    close(state.pose.up.z, std::cos(.4f), .005f, "D6 coupled swing cone");
    world.removeJoint(joint);

    // Start near +pi and ask for a rotation near -pi. Following the
    // shortest arc initially increases the angle, then wraps through pi.
    Pose pose;
    pose.right = {std::cos(3.f), std::sin(3.f), 0};
    pose.forward = {-pose.right.y, pose.right.x, 0};
    world.setPose(id, pose);
    world.setVelocity(id, {});
    d6.slerpDrive = true;
    for (auto &drive : d6.angular) {
        drive.spring = 10;
        drive.damping = 1.5f;
    }
    d6.angular[2].position = -3.f;
    world.createJoint(d6);
    tick(world);
    check(world.state(id).angularVelocity.z > 0, "D6 drive follows the shortest rotation");
    tick(world, 90);
    close(world.state(id).pose.right.y, std::sin(-3.f), .001f, "D6 rotation reaches target");
}
} // namespace

int main()
{
    try {
        collections();
        reloads();
        hullsAndAttachedTriggers();
        compound();
        selfTriggerFilter();
        triggerFilterOwners();
        triggers();
        triggerOwnership();
        triggerMotion();
        shapeResponseFlags();
        compoundMaterials();
        contacts();
        kinematicSteps();
        motionReadback();
        movingContacts();
        joints();
        advancedJoints();
        coupledJoints();
        std::puts("Campaign bodies, filters, contacts, triggers, impulses, sleep and joints passed");
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Campaign body test failed. %s\n", e.what());
        return 1;
    }
}
