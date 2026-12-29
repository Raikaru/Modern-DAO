// Compare timing, free flight and contact response. The vendor scene and the
// Box3D scene both use the production Simulation contract.
#include "physics/world.h"
#include "phys_common.h"
#include <Port/Providers/PhysXSimulation.h>
#include <algorithm>

namespace {
using namespace dao::collision;
using physics_test::check;
namespace config = dao::port::physics;

Area platform()
{
    Shape floor;
    floor.extents = {15, 15, .5f};
    floor.local.position.z = -.5f;
    Actor actor;
    actor.shapes.push_back(floor);
    Area area;
    area.actors.push_back(actor);
    return area;
}

// The campaign observes raycastAllShapes. A ray that starts inside a shape
// is handled differently for the three primitive types by the reference SDK.
void rayOrigins(physics_test::Engine &engine)
{
    NxSceneDesc desc;
    desc.flags = NX_SF_DISABLE_SCENE_MUTEX;
    auto *scene = engine.sdk->createScene(desc);
    check(scene, "create ray test world");
    NxBoxShapeDesc box;
    NxSphereShapeDesc sphere;
    NxCapsuleShapeDesc capsule;
    box.dimensions = NxVec3(.5f, .5f, .5f);
    sphere.radius = capsule.radius = .5f;
    capsule.height = 2;
    Area area;
    for (NxShapeDesc *primitive : {static_cast<NxShapeDesc *>(&box), static_cast<NxShapeDesc *>(&sphere),
                                   static_cast<NxShapeDesc *>(&capsule)}) {
        NxActorDesc actor;
        const float x = 4.f * area.actors.size();
        actor.shapes.pushBack(primitive);
        actor.globalPose.t = NxVec3(x, 0, 0);
        check(scene->createActor(actor), "create ray test primitive");
        Shape shape;
        shape.kind = primitive == &box ? Kind::box : primitive == &sphere ? Kind::sphere : Kind::capsule;
        shape.local.position = {x, 0, 0};
        shape.radius = .5f;
        shape.extents = {.5f, .5f, .5f};
        shape.height = 2;
        shape.mask = 1;
        area.actors.emplace_back().shapes.push_back(shape);
    }
    World candidate(area);
    for (const auto &actor : area.actors) {
        const float x = actor.shapes[0].local.position.x;
        for (float z : {1.f, .5f, .1f, 0.f, -.1f, -1.f}) {
            struct First final : NxUserRaycastReport {
                float distance = -1;
                bool onHit(const NxRaycastHit &hit) override
                {
                    if (distance < 0 || hit.distance < distance) distance = hit.distance;
                    return true;
                }
            } ref;
            NxRay ray;
            ray.orig = NxVec3(x, 0, z);
            ray.dir = NxVec3(0, 0, -1);
            scene->raycastAllShapes(ray, ref, NX_STATIC_SHAPES, 0xffffffffu, 10);
            const Vec3 origin{x, 0, z}, delta{0, 0, -10};
            for (const auto &hit : {candidate.campaignRay(origin, delta),
                                    candidate.campaignRay(origin, delta, RayLayers{1})}) {
                check(bool(hit) == (ref.distance >= 0), "primitive ray hit");
                check(!hit || std::abs(hit->distance - ref.distance) < .0001f, "primitive ray distance");
            }
        }
    }
    engine.sdk->releaseScene(*scene);
}

// Test the scene query, including its world-space bounds test. A direct
// NxShape::raycast alone has different edge behavior.
void parallelFaces(physics_test::Engine &engine)
{
    for (float angle : {0.f, .7f}) {
        NxSceneDesc desc;
        desc.flags = NX_SF_DISABLE_SCENE_MUTEX;
        auto *scene = engine.sdk->createScene(desc);
        check(scene, "create edge fixture");
        NxBoxShapeDesc box;
        box.dimensions = NxVec3(.75f, .5f, .4f);
        NxActorDesc actor;
        actor.shapes.pushBack(&box);
        actor.globalPose.M.rotZ(angle);
        check(scene->createActor(actor), "create edge box");
        Shape shape;
        const float c = std::cos(angle), s = std::sin(angle);
        shape.local.right = {c, s, 0};
        shape.local.forward = {-s, c, 0};
        shape.extents = {.75f, .5f, .4f};
        shape.mask = 1;
        Area area;
        area.actors.emplace_back().shapes.push_back(shape);
        World candidate(area);
        for (float side : {-1.f, 1.f}) {
            for (float gap : {-.00002f, -.000005f, .000005f, .00002f}) {
                struct Result final : NxUserRaycastReport {
                    float distance = -1;
                    bool onHit(const NxRaycastHit &hit) override { distance = hit.distance; return true; }
                } result;
                NxRay ray;
                ray.orig = actor.globalPose * NxVec3(0, side * (.5f + gap), 3);
                ray.dir = NxVec3(0, 0, -1);
                scene->raycastAllShapes(ray, result, NX_STATIC_SHAPES, 0xffffffffu, 2048);
                const Vec3 start{ray.orig.x, ray.orig.y, ray.orig.z};
                const auto hit = candidate.campaignRay(start, {0, 0, -2048}, RayLayers{1});
                check(bool(hit) == (result.distance >= 0), "parallel ray hit");
                check(!hit || std::abs(hit->distance - result.distance) < .0001f, "parallel ray distance");
            }
        }
        engine.sdk->releaseScene(*scene);
    }
}

void compare(physics_test::Engine &engine, bool variable, bool box, float height)
{
    NxSceneDesc desc;
    desc.flags = NX_SF_DISABLE_SCENE_MUTEX;
    desc.gravity = NxVec3(0, 0, config::gravity);
    desc.maxTimestep = config::maxStep;
    desc.maxIter = config::maxIterations;
    auto *scene = engine.sdk->createScene(desc);
    check(scene, "create test world");
    auto *material = scene->getMaterialFromIndex(0);
    material->setRestitution(config::restitution);
    material->setStaticFriction(config::friction);
    material->setDynamicFriction(config::friction);

    NxActorDesc platformDesc;
    NxBoxShapeDesc floor;
    floor.dimensions = NxVec3(15, 15, .5f);
    floor.group = 5;
    platformDesc.shapes.pushBack(&floor);
    platformDesc.globalPose.t = NxVec3(0, 0, -.5f);
    check(scene->createActor(platformDesc), "create test floor");

    NxBodyDesc body;
    NxActorDesc actor;
    NxBoxShapeDesc cube;
    NxSphereShapeDesc sphere;
    cube.dimensions = NxVec3(.5f, .5f, .5f);
    sphere.radius = .5f;
    cube.group = sphere.group = 1;
    if (box) actor.shapes.pushBack(&cube);
    else actor.shapes.pushBack(&sphere);
    actor.body = &body;
    actor.density = 1;
    actor.globalPose.t = NxVec3(0, 0, height);
    const auto *object = scene->createActor(actor);
    check(object, "create test actor");
    auto original = dao::port::simulation::bind(*scene);
    World candidate(platform());
    Shape shape;
    shape.kind = box ? Kind::box : Kind::sphere;
    shape.radius = .5f;
    shape.extents = {.5f, .5f, .5f};
    shape.group = 1;
    const auto index = candidate.spawn(shape, {0, 0, height}, {});
    original.configure(config::maxStep, config::maxIterations, variable);
    candidate.configure(config::maxStep, config::maxIterations, variable);

    float flight = 0, afterContact = 0, bounceA = 0, bounceB = 0, a = 0, b = 0;
    int firstA = -1, firstB = -1;
    unsigned timing = 0;
    for (int frame = 1; frame <= 360; ++frame) {
        const float dt = 1.f / 60.f;
        original.submit(dt);
        candidate.submit(dt);
        const auto left = original.finish();
        const auto right = candidate.finish();
        timing += left == right;
        const auto state = candidate.state(index);
        a = object->getGlobalPosition().z;
        b = state.position.z;
        check(std::isfinite(a) && std::isfinite(b), "invalid position");
        if (firstA < 0 && object->getLinearVelocity().z > 0) firstA = frame;
        if (firstB < 0 && state.velocity.z > 0) firstB = frame;
        if (firstA >= 0) bounceA = std::max(bounceA, a);
        if (firstB >= 0) bounceB = std::max(bounceB, b);
        if (firstA < 0 && firstB < 0) flight = std::max(flight, std::abs(b - a));
        else afterContact = std::max(afterContact, std::abs(b - a));
    }
    std::printf("h=%.4g %s %s timing=%u/360 flight=%.8g contact=%d/%d peak=%.9g/%.9g "
                "post_contact_error=%.8g settled=%.9g/%.9g\n",
                height, box ? "cube" : "sphere", variable ? "variable" : "fixed",
                timing, flight, firstA, firstB, bounceA, bounceB, afterContact, a, b);
    engine.sdk->releaseScene(*scene);
    check(timing == 360 && flight < .001f, "timing and flight");
    check(firstA > 0 && firstA == firstB && std::abs(bounceA - bounceB) < .001f, "initial rebound");
    check(std::abs(a - b) < .01f, "resting contact");
}
} // namespace

int main()
{
    try {
        physics_test::Engine engine;
        rayOrigins(engine);
        parallelFaces(engine);
        std::printf("SDK bounce threshold %.6g\n", engine.sdk->getParameter(NX_BOUNCE_THRESHOLD));
        const float heights[] = {1, 1.25f, 1.75f, 2, 2.125f, 2.4f, 2.75f, 3, 3.66f,
                                 4, 4.5f, 5, 5.125f, 6, 6.35f, 7.55f, 8, 9.6f};
        for (bool box : {false, true})
            for (bool variable : {false, true})
                for (float h : heights) compare(engine, variable, box, h);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Dynamic comparison failed. %s\n", e.what());
        return 1;
    }
}
