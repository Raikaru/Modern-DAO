#include "physics.h"
#include "collision_pack.h"
#include "navigation.h"
#include "physics/cloth.h"
#include "physics/queries.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace dao::vita {
namespace {
namespace sim = dao::collision;
namespace settings = dao::port::physics;
using settings::Capsule;
using sim::BodyId;
using sim::World;

constexpr unsigned rigidCount = 8, clothWidth = 8;
constexpr float clothSpacing = .07f;
constexpr unsigned terrainLayers = 0x02000024u, unwalkable = 1u << 24;

Vec3 raise(Vec3 p, float amount) { p.z += amount; return p; }
bool finite(Vec3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
float square(float x) { return x*x; }
float distance2(Vec3 a, Vec3 b) { return square(a.x-b.x) + square(a.y-b.y) + square(a.z-b.z); }

sim::QueryFilter movementFilter()
{
    sim::QueryFilter filter;
    filter.groups = settings::movementMask;
    filter.include = settings::movementMask;
    filter.triggers = false;
    return filter;
}

sim::Motion advance(const World &world, const Capsule &cap, Vec3 feet, float dx, float dy, BodyId self);

std::optional<Vec3> standing(const Physics &area, Vec3 seed, const Capsule &cap,
                             bool *staticObstruction = nullptr, BodyId self = sim::noBody)
{
    const auto floor = area.terrain(seed);
    if (!floor || floor->normal.z < .5f) return {};
    auto center = raise(floor->point, cap.centerAboveFeet + settings::controllerSkin);
    const auto settled = self==sim::noBody ? area.world().move(cap,center,0,0) :
                         advance(area.world(),cap,raise(floor->point,settings::controllerSkin),0,0,self);
    if (!settled.ground || !finite(settled.center) ||
        std::abs(settled.center.z - center.z) > settings::stepOffset) return {};
    center = settled.center;
    const auto shape = sim::QueryShape::capsule(raise(center, -.5f * cap.height),
                                               raise(center, .5f * cap.height), cap.radius);
    auto filter = movementFilter();
    filter.ignore = self;
    for (const auto &hit : sim::overlap(area.world(), shape, filter)) {
        if (hit.penetration <= .0001f) continue;
        if (staticObstruction && hit.info.type==sim::BodyType::fixed &&
            distance2(floor->point,seed)<=square(settings::stepOffset))
            *staticObstruction = true;
        return {};
    }
    return raise(center, -cap.centerAboveFeet);
}

// World::move supplies the game's downward pass and low-ceiling retry. A
// registered crowd member also needs its own body excluded from its sweep.
sim::Motion advance(const World &world, const Capsule &cap, Vec3 feet, float dx, float dy, BodyId self)
{
    const auto center = raise(feet, cap.centerAboveFeet);
    if (self == sim::noBody) return world.move(cap, center, dx, dy);
    auto filter = movementFilter();
    filter.ignore = self;
    auto config = sim::ControllerSettings::campaign();
    config.radius = cap.radius;
    config.height = cap.height;
    const Vec3 delta{dx, dy, settings::downMove};
    sim::Motion result = sim::moveControllerSummary(world, config, center, delta, filter);
    if (result.ceiling) {
        config.step = 0;
        result = sim::moveControllerSummary(world, config, center, delta, filter);
        result.retried = true;
    }
    return result;
}

PlayerStep walk(const World &world, const Capsule &cap, Vec3 feet, float dx, float dy, BodyId self = sim::noBody,
                bool *finiteTick = nullptr)
{
    const auto motion = advance(world, cap, feet, dx, dy, self);
    const Vec3 next = raise(motion.center, -cap.centerAboveFeet);
    // There is no area-transition or falling state in the handheld viewer.
    // Stop at a void or a large drop instead of repeatedly applying -9.81.
    const bool valid = finite(next) && finite(motion.normal);
    if (finiteTick) *finiteTick &= valid;
    const bool accepted = motion.ground && valid && next.z >= feet.z - 2 * settings::stepOffset;
    return {accepted ? next : feet, motion.normal, accepted, motion.ground,
            motion.side, motion.ceiling, motion.retried};
}

struct Agent {
    Vec3 feet, next;
    BodyId id = sim::noBody;
};

std::vector<Agent> placement(const Physics &area, const Capsule &cap, unsigned count)
{
    std::vector<Agent> agents;
    agents.reserve(count);
    const auto origin = area.feet();
    agents.push_back({origin, origin});
    // Expand from the player in a deterministic square spiral. Only real,
    // unoccupied floor candidates count toward the requested population.
    const float spacing = 2 * (cap.radius + settings::controllerSkin) + .15f;
    auto place = [&](int x, int y) {
        if (agents.size() >= count) return;
        const Vec3 seed{origin.x + spacing*x, origin.y + spacing*y, origin.z};
        const auto foot = standing(area, seed, cap);
        if (foot && std::abs(foot->z - origin.z) <= 1.5f) agents.push_back({*foot, *foot});
    };
    for (int ring = 1; agents.size() < count && ring <= 16; ++ring) {
        for (int i = -ring; i < ring; ++i) {
            place(i, -ring);
            place(ring, i);
            place(-i, ring);
            place(-ring, -i);
        }
    }
    if (agents.size() != count) throw std::runtime_error("Insufficient clear terrain for controller count");
    return agents;
}

sim::Shape characterShape(const Capsule &cap)
{
    sim::Shape shape;
    shape.kind = sim::Kind::capsule;
    shape.radius = cap.radius;
    shape.height = cap.height;
    shape.local.forward = {0, 0, 1};
    shape.local.up = {0, -1, 0};
    shape.group = 4;
    shape.mask = 0x10;
    return shape;
}

// Reverse removal also restores the world's body slot order on cancellation.
class TemporaryBodies {
public:
    explicit TemporaryBodies(World &world) : scene(world) {}
    ~TemporaryBodies()
    {
        while (used) scene.removeBody(ids[--used]);
        scene.submit(0);
    }

    BodyId create(const sim::Shape &shape, Vec3 position, const sim::BodyOptions &options)
    {
        sim::Actor actor;
        actor.pose.position = position;
        actor.shapes.push_back(shape);
        const auto id = scene.createBody(actor, options);
        ids.at(used++) = id;
        return id;
    }

    void visitors(std::vector<Agent> &agents, const Capsule &cap)
    {
        const auto shape = characterShape(cap);
        sim::BodyOptions options;
        options.type = sim::BodyType::kinematic;
        options.actorGroup = 4;
        for (auto &agent : agents)
            agent.id = create(shape, raise(agent.feet, cap.centerAboveFeet), options);
    }

private:
    World &scene;
    std::array<BodyId, 64 + rigidCount + 1> ids{};
    unsigned used = 0;
};

sim::Cloth sheet(Vec3 anchor)
{
    std::array<Vec3, clothWidth * clothWidth> points{};
    std::array<unsigned, 6 * (clothWidth-1)*(clothWidth-1)> indices{};
    unsigned n = 0;
    for (unsigned y = 0; y < clothWidth; ++y) {
        for (unsigned x = 0; x < clothWidth; ++x) {
            const auto i = y*clothWidth + x;
            points[i] = {anchor.x + x*clothSpacing, anchor.y - y*clothSpacing, anchor.z};
            if (x+1 < clothWidth && y+1 < clothWidth)
                for (const auto v : {i, i+1, i+clothWidth, i+1, i+1+clothWidth, i+clothWidth}) indices[n++] = v;
        }
    }
    const auto bytes = sim::Cloth::cook({unsigned(points.size()), n/3, points.data(), indices.data(),
                                         sizeof(Vec3), sizeof(unsigned), 0});
    sim::ClothSettings options;
    options.damping = .1f;
    options.sleepSpeed = 0;
    auto cloth = sim::Cloth::create(bytes.data(), bytes.size(), {}, options);
    if (!cloth) throw std::runtime_error("Could not create area cloth");
    return std::move(*cloth);
}

// The digest covers the query and movement results only. Solver contacts
// can change the path of individual free bodies between reused scenes.
void mix(std::uint32_t &digest, std::uint32_t value)
{
    digest = (digest ^ value) * 16777619u;
}

void mix(std::uint32_t &digest, Vec3 value)
{
    for (float x : {value.x, value.y, value.z}) {
        if (!std::isfinite(x)) mix(digest, 0xffffffffu);
        else mix(digest, std::uint32_t(std::lround(std::clamp(x, -1.e6f, 1.e6f) * 1024.f)));
    }
}

struct Checks {
    bool finite = true, correct = true;
};

struct Mixed {
    BodyId sensor;
    std::array<BodyId, rigidCount> balls{};
    sim::Cloth cloth;

    Mixed(TemporaryBodies &bodies, const std::vector<Agent> &agents, const Capsule &cap)
        : cloth(sheet(raise(agents.front().feet, 1.35f)))
    {
        sim::Shape trigger;
        trigger.extents = {.6f, .6f, 1};
        trigger.group = 3;
        trigger.flags = 7;
        sensor = bodies.create(trigger, raise(agents.front().feet, cap.centerAboveFeet), {});
        sim::Shape sphere;
        sphere.kind = sim::Kind::sphere;
        sphere.radius = .12f;
        sphere.group = 1; // contacts against the area's static group 5
        sim::BodyOptions options;
        options.type = sim::BodyType::dynamic;
        options.restitution = .1f;
        options.allowSleep = false;
        for (unsigned i = 0; i < balls.size(); ++i) {
            const auto p = agents[i % agents.size()].feet;
            balls[i] = bodies.create(sphere, raise(p, .5f + .08f*i), options);
        }
    }

    void bodies(World &world, unsigned frame, PhysicsReport &report, Checks &checks)
    {
        if (frame && frame % 30 == 0)
            for (auto id : balls) world.setVelocity(id, {0, 0, 2.5f});
        world.submit(settings::maxStep);
        checks.correct &= world.finish() == 1;
        for (auto id : balls) {
            const auto state = world.state(id);
            checks.finite &= finite(state.position) && finite(state.velocity) && finite(state.angularVelocity);
            checks.correct &= state.enabled && !state.asleep;
        }
        unsigned triggered = 0, contacts = 0;
        for (const auto &event : world.events()) {
            if (event.a.body == sensor) {
                ++triggered;
                checks.correct &= event.b.group == 4;
            } else if (event.type == sim::EventType::contactBegin || event.type == sim::EventType::contactStay) {
                ++contacts;
                checks.finite &= finite(event.point) && finite(event.normal) && std::isfinite(event.impulse);
            }
        }
        if (frame == 0) checks.correct &= triggered > 0;
        report.triggers += triggered;
        report.contacts += contacts;
    }

    void fabric(Vec3 feet, Checks &checks)
    {
        const auto left = raise(feet, 1.35f);
        auto right = left;
        right.x += (clothWidth-1) * clothSpacing;
        checks.correct &= cloth.pin(0, left) && cloth.pin(clothWidth-1, right);
        checks.correct &= cloth.step(settings::maxStep, {0, 0, settings::gravity});
        const auto &p = cloth.positions();
        const auto &n = cloth.normals();
        for (unsigned i = 0; i < p.size(); ++i) checks.finite &= finite(p[i]) && finite(n[i]);
        checks.correct &= distance2(p.front(), left) < 1.e-6f && distance2(p[clothWidth-1], right) < 1.e-6f;
    }
};
} // namespace

Physics::Physics(const void *data, std::size_t size)
    : Physics(isPackedCollision(data, size) ? unpackCollision(data, size) : sim::Area::decode(data, size))
{
}

Physics::Physics(const sim::Area &area)
    : scene(std::make_unique<World>(area)), actors(area.actors.size())
{
    scene->configure(settings::maxStep, 1, false);
}

std::size_t Physics::shapeCount() const { return scene->shapeCount(); }

std::optional<sim::Hit> Physics::ray(Vec3 start, Vec3 displacement, std::uint32_t mask, BodyId self) const
{
    const auto length2 = distance2(displacement, {});
    if (!finite(start) || !(length2 > 0 && std::isfinite(length2))) return {};
    sim::QueryFilter filter;
    filter.include = mask;
    filter.ignore = self;
    return sim::raycastClosest(*scene, start, displacement, filter);
}

std::optional<sim::Hit> Physics::terrain(Vec3 feet, float above, float below) const
{
    if (!finite(feet) || !(above >= 0 && below >= 0 && above + below > 0 && std::isfinite(above + below)))
        return {};
    sim::QueryFilter filter;
    filter.include = terrainLayers;
    filter.exclude = unwalkable;
    filter.dynamics = filter.triggers = false;
    // Like CCArea::GroundHeight's stacked-floor fallback, choose the
    // eligible level nearest the requested height.
    return sim::raycastGround(*scene, raise(feet, above), {0, 0, -above-below}, feet.z, filter);
}

bool Physics::spawn(Vec3 feet, float height, float appearanceRadius)
{
    if (!(height > 0 && appearanceRadius > 0 && std::isfinite(height) && std::isfinite(appearanceRadius)))
        return false;
    const auto candidate = settings::creatureCapsule(height, appearanceRadius, true);
    const auto location = standing(*this, feet, candidate);
    if (!location) return false;
    capsule = candidate;
    position = *location;
    placed = true;
    return true;
}

bool Physics::snap(Vec3 feet)
{
    if (!placed) return false;
    const auto location = standing(*this, feet, capsule);
    if (!location) return false;
    position = *location;
    return true;
}

std::optional<Vec3> Physics::standAt(Vec3 feet, const Capsule &cap, BodyId self) const
{
    return standing(*this,feet,cap,nullptr,self);
}

namespace {
template <typename Candidate>
std::optional<Vec3> searchRings(Vec3 seed, const dpl::NavigationGrid &grid,
                                float maxRadius, const Candidate &candidate)
{
    if (grid.empty()) return {};
    // CCArea::GetSafeLocation visits horizontal pairs including corners
    // before vertical pairs. Integer indices guarantee forward progress
    // even when float coordinates have less precision than a half cell.
    const float step = grid.header().cell*.5f;
    const int rings = int(maxRadius/step);
    for (int i=1; i<=rings; ++i) {
        const float ring = step*i;
        for (int j=-i; j<=i; ++j) {
            const float x = seed.x+step*j;
            if (const auto feet = candidate(x,seed.y-ring)) return feet;
            if (const auto feet = candidate(x,seed.y+ring)) return feet;
        }
        for (int j=1-i; j<i; ++j) {
            const float y = seed.y+step*j;
            if (const auto feet = candidate(seed.x-ring,y)) return feet;
            if (const auto feet = candidate(seed.x+ring,y)) return feet;
        }
    }
    return {};
}
} // namespace

std::optional<Vec3> Physics::placeResident(Vec3 seed, const Capsule &cap,
                                           const dpl::NavigationGrid &grid) const
{
    bool obstructed = false;
    if (const auto feet = standing(*this,seed,cap,&obstructed)) {
        if (distance2(*feet,seed)<=square(settings::stepOffset)) return feet;
        // Initial SnapToGround uses GroundHeight, not a walking step.
        // Some placed creatures start suspended above a slope. Only
        // accept a longer drop at this XY when the navigation grid
        // confirms the same floor within one controller's height.
        const float drop = seed.z-feet->z;
        if (drop>0 && drop<=cap.height+2*cap.radius) {
            const auto z = grid.clearHeight(seed.x,seed.y,.5f*cap.radius);
            if (z && std::abs(feet->z-*z)<=settings::stepOffset) return feet;
        }
        return {};
    }
    if (!obstructed || grid.empty()) return {};

    // For a non-party creature SetupMovementPath and creatureCapsule both
    // use max(.1, appearance.radius * .6). IsLocationSafe checks a half-
    // radius path circle, then casts from the high corner to the low one.
    const float r = cap.radius;
    const auto candidate = [&](float x, float y) -> std::optional<Vec3> {
        const auto z = grid.clearHeight(x,y,r*.5f);
        if (!z) return {};
        const Vec3 high{x+r,y+r,*z+2*r+.500001f};
        if (sim::raycastClosest(world(),high,{-2*r,-2*r,-2*r},movementFilter())) return {};
        // As on initial placement, require Box3D support on this level and
        // enough clearance for the full capsule before installing a body.
        const auto feet = standing(*this,{x,y,*z},cap);
        if (!feet || std::abs(feet->z-*z)>settings::stepOffset) return {};
        return feet;
    };
    return searchRings(seed,grid,10.f,candidate);
}

std::optional<Vec3> Physics::safePosition(Vec3 seed, const Capsule &cap,
                                          const dpl::NavigationGrid &grid, bool prone,
                                          const std::function<bool(Vec3)> &available) const
{
    if (!finite(seed)) return {};
    auto filter = movementFilter();
    // The live kinematic bodies can still be at their old positions.
    // Scene checks the pending doors and residents for each candidate.
    filter.dynamics = false;
    const float r = cap.radius;
    const auto origin = terrain(seed);
    const auto start = origin ? origin->point : seed;
    const auto candidate = [&](float x, float y) -> std::optional<Vec3> {
        const bool first = x==seed.x && y==seed.y;
        const auto z = grid.empty() ? std::optional<float>(seed.z) : grid.clearHeight(x,y,.5f*r);
        if (!z) return {};
        const auto floor = first ? origin : terrain({x,y,*z});
        if (!floor || floor->normal.z<.5f ||
            (!grid.empty() && std::abs(floor->point.z-*z)>settings::stepOffset)) return {};
        const auto p = floor->point;
        const Vec3 high{p.x+r,p.y+r,p.z+2*r+.500001f};
        if (sim::raycastClosest(world(),high,{-2*r,-2*r,-2*r},filter)) return {};
        if (!first && sim::raycastClosest(world(),raise(start,.500001f),
                                           {p.x-start.x,p.y-start.y,p.z-start.z},filter)) return {};
        if (!prone) {
            const auto center = raise(p,cap.centerAboveFeet+settings::controllerSkin);
            const auto shape = sim::QueryShape::capsule(raise(center,-.5f*cap.height),
                                                         raise(center,.5f*cap.height),r);
            for (const auto &hit : sim::overlap(world(),shape,filter))
                if (hit.penetration>.0001f) return {};
        }
        if (!available(p)) return {};
        return p;
    };
    if (const auto p = candidate(seed.x,seed.y)) return p;
    // GetSafeLocation(reachable=true) stops here if the seed itself
    // lies inside solid scenery. Do not relocate through a wall.
    const float radius = std::min(.15f,r);
    const auto probe = sim::QueryShape::sphere(raise(start,radius+.500001f),radius);
    auto blockers = filter;
    blockers.groups = 0x2011124u;
    blockers.include = blockers.groups;
    if (!sim::overlap(world(),probe,blockers).empty()) return {};
    return searchRings(seed,grid,5.f,candidate);
}

sim::BodyId Physics::addResident(Vec3 feet, const Capsule &cap, bool active)
{
    sim::Actor actor;
    actor.pose.position = raise(feet, cap.centerAboveFeet);
    actor.shapes.push_back(characterShape(cap));
    sim::BodyOptions options;
    options.enabled = active;
    options.type = sim::BodyType::kinematic;
    options.actorGroup = 4;
    return scene->createBody(actor,options);
}

void Physics::positionResident(BodyId body, Vec3 feet, const Capsule &cap)
{
    auto pose = scene->actor(body).pose;
    pose.position = raise(feet,cap.centerAboveFeet);
    scene->setPose(body,pose);
}

sim::BodyId Physics::addDoor(const sim::Actor &actor)
{
    sim::BodyOptions options;
    options.type = sim::BodyType::kinematic;
    options.actorGroup = 8;
    options.enabled = false;
    return scene->createBody(actor,options);
}

void Physics::setPlacementActive(sim::BodyId body, bool active)
{
    scene->setEnabled(body,active);
}

PlayerStep Physics::stepFrom(Vec3 feet, const Capsule &cap, float dx, float dy, BodyId self) const
{
    if (!finite(feet) || !std::isfinite(square(dx)+square(dy))) return {feet};
    return walk(*scene,cap,feet,dx,dy,self);
}

PlayerStep Physics::move(float dx, float dy)
{
    if (!placed || !std::isfinite(square(dx) + square(dy))) return {position};
    const auto step = walk(*scene, capsule, position, dx, dy);
    if (step.accepted) position = step.feet;
    return step;
}

bool PhysicsReport::passed() const
{
    return !cancelled && !ticks.empty() && finiteTicks == ticks.size() && correctTicks == ticks.size() &&
           moves == controllers * ticks.size() && grounded > 0 && rays == moves && rayHits > 0 &&
           (!bodies || triggers > 0);
}

PhysicsReport Physics::run(Workload mode, unsigned controllers, unsigned ticks, Clock clock, Cancel cancel)
{
    if (!placed) throw std::logic_error("Place a player before running area physics");
    if (controllers != 1 && controllers != 4 && controllers != 16 && controllers != 32 && controllers != 64)
        throw std::invalid_argument("Unsupported controller count");
    if ((mode != Workload::motion && mode != Workload::mixed) || !ticks || !clock ||
        ticks > std::numeric_limits<unsigned>::max() / controllers)
        throw std::invalid_argument("Invalid physics workload");

    PhysicsReport result;
    result.controllers = controllers;
    result.ticks.reserve(ticks);
    result.digest = 2166136261u;
    mix(result.digest, controllers);
    auto agents = placement(*this, capsule, controllers);
    TemporaryBodies temporary(*scene);
    std::optional<Mixed> mixed;
    if (mode == Workload::mixed) {
        // Expire contact snapshots from earlier runs before assigning IDs.
        scene->submit(settings::maxStep);
        scene->finish();
        mixed.emplace(temporary, agents, capsule);
        result.bodies = rigidCount;
        result.particles = clothWidth*clothWidth;
    }
    if (controllers > 1 || mixed) temporary.visitors(agents, capsule);

    // Closed, phase-shifted square walks keep the crowd close to the seed.
    constexpr Vec3 directions[] = {{.04f,0,0}, {0,.04f,0}, {-.04f,0,0}, {0,-.04f,0}};
    for (unsigned frame = 0; frame < ticks; ++frame) {
        if (cancel && cancel()) {
            result.cancelled = true;
            break;
        }
        Checks checks;
        TickTime time;
        const auto start = clock();
        // Every sweep observes every other agent at the previous tick.
        // Publish new poses only after the last proposal is complete.
        for (unsigned i = 0; i < controllers; ++i) {
            auto &agent = agents[i];
            const auto v = directions[(frame/24 + i) % 4];
            const auto step = walk(*scene, capsule, agent.feet, v.x, v.y, agent.id, &checks.finite);
            agent.next = step.feet;
            checks.correct &= !step.accepted || (step.ground && distance2(step.feet, agent.feet) < 1.1f);
            ++result.moves;
            result.grounded += step.ground;
            result.blocked += !step.accepted;
            result.sides += step.side;
            result.ceilings += step.ceiling;
            result.retries += step.retried;
            mix(result.digest, step.feet);
            mix(result.digest, step.normal);
            mix(result.digest, step.ground | step.side << 1 | step.ceiling << 2 | step.retried << 3 |
                               step.accepted << 4);
        }
        for (auto &agent : agents) {
            agent.feet = agent.next;
            if (agent.id == sim::noBody) continue;
            sim::Pose pose;
            pose.position = raise(agent.feet, capsule.centerAboveFeet);
            scene->setPose(agent.id, pose);
        }
        const auto moved = clock();
        for (const auto &agent : agents) {
            ++result.rays;
            const auto hit = terrain(agent.feet, 1, 2);
            if (hit) {
                ++result.rayHits;
                checks.finite &= finite(hit->point) && finite(hit->normal) && std::isfinite(hit->distance);
                checks.correct &= hit->distance >= 0 && hit->distance <= 3 && hit->normal.z > 0 &&
                                  (hit->mask & terrainLayers) && !(hit->mask & unwalkable);
                mix(result.digest, hit->point);
                mix(result.digest, hit->normal);
                mix(result.digest, hit->mask);
            } else mix(result.digest, 0);
        }
        auto end = clock();
        if (moved < start || end < moved) throw std::runtime_error("Non-monotonic physics clock");
        time.movementUs = moved - start;
        time.raysUs = end - moved;
        if (mixed) {
            mixed->bodies(*scene, frame, result, checks);
            const auto simulated = clock();
            mixed->fabric(agents.front().feet, checks);
            const auto clothed = clock();
            if (simulated < end || clothed < simulated) throw std::runtime_error("Non-monotonic physics clock");
            time.bodiesUs = simulated - end;
            time.clothUs = clothed - simulated;
            end = clothed;
        }
        time.totalUs = end - start;
        result.ticks.push_back(time);
        result.finiteTicks += checks.finite;
        result.correctTicks += checks.finite && checks.correct;
        if (!checks.finite) break;
    }
    return result;
}
} // namespace dao::vita
