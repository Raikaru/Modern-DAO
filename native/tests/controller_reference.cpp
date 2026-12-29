// Opt-in reference executable only. Use the observer and static collection
// loader exercised by dao_areas. No SDK dependency enters dao_collision.
#include "engine/controller_record.h"
#include "area_observer.h"
#include <NxBoxController.h>

namespace dao::bench::moves {
using physics_test::check;
namespace Format = physics_test::Format;

struct Reference::State {
    physics_test::Engine engine;
    physics_test::Observer observer;
    NxScene *scene = nullptr;
    NxControllerManager *manager = nullptr;

    ~State()
    {
        if (manager) NxReleaseControllerManager(manager);
        if (scene) engine.sdk->releaseScene(*scene);
    }
};

Reference::Reference(const std::vector<unsigned char> &bytes) : state(std::make_unique<State>())
{
    Format::Data data;
    std::vector<unsigned char> nxu;
    check(Format::Parse(bytes.data(), bytes.size(), data), "reference area envelope");
    check(Format::Collection(data, NX_SDK_VERSION_NUMBER, nxu), "reference area format");

    auto &observer = state->observer;
    auto &sdk = *state->engine.sdk;
    observer.decode(data);
    NxSceneDesc desc;
    desc.gravity = NxVec3(0, 0, -9.81f);
    desc.simType = NX_SIMULATION_SW;
    state->scene = sdk.createScene(desc);
    check(state->scene, "reference scene");
    auto &scene = *state->scene;

    NXU::setErrorReport(&observer);
    auto *collection = NXU::loadCollection("Static Physics", NXU::FT_BINARY, nxu.data(), int(nxu.size()));
    const bool loaded = collection && NXU::instantiateCollection(collection, sdk, &scene, nullptr, &observer);
    if (collection) NXU::releaseCollection(collection);
    NXU::releasePersistentMemory();
    NXU::setErrorReport(nullptr);
    check(loaded && scene.getNbActors() == observer.actors && observer.actorRecords == data.actorCount &&
          observer.shapeRecords == data.shapeCount && !observer.links && !observer.failures,
          "reference area instance counts");
    scene.simulate(1.f / 60.f);
    scene.flushStream();
    check(scene.fetchResults(NX_RIGID_BODY_FINISHED, true), "reference scene ready");
    state->manager = NxCreateControllerManager(&NxGetFoundationSDK()->getAllocator());
    check(state->manager, "reference controller manager");
}

Reference::~Reference() = default;

Outcome Reference::replay(const Move &m)
{
    auto &scene = *state->scene;
    // The reference game passes an all-zero filter when groupsMask is
    // absent. The controller still receives the separate active groups.
    NxGroupsMask mask;
    mask.bits0 = m.mask;
    mask.bits1 = mask.bits2 = mask.bits3 = 0;
    scene.setFilterBool(true);
    scene.setFilterOps(NX_FILTEROP_AND, NX_FILTEROP_AND, NX_FILTEROP_AND);
    scene.setFilterConstant0(mask);
    scene.setFilterConstant1(mask);

    // Start a fresh controller for every invocation. This discards cached
    // sweeps and prevents smoothing, retries or other controllers leaking
    // between independent samples, even when the log contains many actors.
    NxCapsuleControllerDesc capsule;
    NxBoxControllerDesc box;
    capsule.radius = m.radius;
    capsule.height = m.height;
    box.extents = NxVec3(m.extentX, m.extentY, m.extentZ);
    NxControllerDesc &desc = m.kind ? static_cast<NxControllerDesc &>(box) : capsule;
    desc.position = NxExtendedVec3(m.start.x, m.start.y, m.start.z);
    desc.upDirection = static_cast<decltype(desc.upDirection)>(m.up);
    desc.skinWidth = m.skin;
    desc.stepOffset = m.step;
    desc.slopeLimit = m.slope;

    auto *controller = state->manager->createController(&scene, desc);
    check(controller, "reference controller");
    NxU32 flags = 0;
    controller->move(NxVec3(m.dx, m.dy, m.dz), m.groups, m.minDistance, flags, m.sharpness, &mask);
    const auto p = controller->getDebugPosition();
    state->manager->releaseController(*controller);
    return {{p.x, p.y, p.z}, flags};
}
} // namespace dao::bench::moves
