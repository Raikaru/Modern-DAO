// Load both providers in one process. Use the game's Z-up convention. The
// floor and falling box are fixtures. All tree colliders come from local SPTs.
#include "protocol.h"
#ifndef _WIN64
#include "runtime32.h"
#endif
#include "phys_common.h"

namespace
{
using physics_test::Engine;
using physics_test::Stream;
using physics_test::check;
using dao_tree::Tree;

void Step(NxScene &scene)
{
    scene.simulate(1.0f / 60.0f);
    scene.flushStream();
    check(scene.fetchResults(NX_RIGID_BODY_FINISHED, true), "Simulation step");
}

void Dynamics(Engine &engine, NxScene &scene)
{
    NxVec3 floorVertices[] = {{-12,-12,0}, {12,-12,0}, {12,12,0}, {-12,12,0}};
    NxU32 floorIndices[] = {0,1,2,0,2,3};
    NxTriangleMeshDesc surface;
    surface.numVertices = 4;
    surface.points = floorVertices;
    surface.pointStrideBytes = sizeof(NxVec3);
    surface.numTriangles = 2;
    surface.triangles = floorIndices;
    surface.triangleStrideBytes = 3 * sizeof(NxU32);
    Stream floorBytes;
    check(surface.isValid() && NxCookTriangleMesh(surface, floorBytes), "Cook triangle surface");
    auto *mesh = engine.sdk->createTriangleMesh(floorBytes);
    check(mesh != nullptr, "Load triangle surface");
    NxTriangleMeshShapeDesc floorShape;
    floorShape.meshData = mesh;
    NxActorDesc ground;
    ground.shapes.pushBack(&floorShape);
    auto *floor = scene.createActor(ground);
    check(floor != nullptr, "Create floor");

    NxVec3 corners[8];
    for (int i = 0; i < 8; ++i)
        corners[i].set(i & 1 ? 0.5f : -0.5f, i & 2 ? 0.5f : -0.5f, i & 4 ? 0.5f : -0.5f);
    NxConvexMeshDesc cube;
    cube.numVertices = 8;
    cube.points = corners;
    cube.pointStrideBytes = sizeof(NxVec3);
    cube.flags = NX_CF_COMPUTE_CONVEX;
    Stream convexBytes;
    check(cube.isValid() && NxCookConvexMesh(cube, convexBytes), "Cook convex hull");
    auto *convex = engine.sdk->createConvexMesh(convexBytes);
    check(convex != nullptr, "Load convex hull");
    NxConvexShapeDesc shape;
    shape.meshData = convex;
    NxBodyDesc body;
    NxActorDesc moving;
    moving.density = 1.0f;
    moving.body = &body;
    moving.shapes.pushBack(&shape);
    moving.globalPose.t = NxVec3(0,0,4);
    auto *box = scene.createActor(moving);
    check(box != nullptr, "Create falling box");

    auto *controllers = NxCreateControllerManager(&NxGetFoundationSDK()->getAllocator());
    check(controllers != nullptr, "Controller manager");
    NxCapsuleControllerDesc cc;
    cc.radius = 0.4f;
    cc.height = 1.0f;
    cc.upDirection = NX_Z;
    cc.position = NxExtendedVec3(-4, 1, 3);
    auto *player = controllers->createController(&scene, cc);
    check(player != nullptr, "Create capsule controller");
    unsigned contacts = 0;
    for (int frame = 0; frame < 180; ++frame) {
        NxU32 hits = 0;
        player->move(NxVec3(0.01f,0,-0.05f), ~NxU32(0), 0.0001f, hits);
        if (hits & NXCC_COLLISION_DOWN)
            ++contacts;
        Step(scene);
        controllers->updateControllers();
        if (frame == 29)
            check(box->getGlobalPosition().z < 3.4f && box->getGlobalPosition().z > 1.f, "Gravity step");
    }
    const double z = box->getGlobalPosition().z;
    auto p = player->getPosition();
    printf("180 steps, body z %.6f, controller x %.6f z %.6f, ground contacts %u\n", z, p.x, p.z, contacts);
    // Each shape permits the global contact skin, 0.05 in the game.
    const double tolerance = 2 * engine.sdk->getParameter(NX_SKIN_WIDTH) + 0.005;
    check(std::abs(z - 0.5) <= tolerance && std::abs(box->getLinearVelocity().z) < 0.02f,
          "Falling box did not settle on floor");
    check(p.z > 0.85 && p.z < 1.25 && p.x > -2.4 && contacts > 90, "Controller did not walk on mesh");
    controllers->releaseController(*player);
    NxReleaseControllerManager(controllers);
    scene.releaseActor(*box);
    scene.releaseActor(*floor);
    engine.sdk->releaseConvexMesh(*convex);
    engine.sdk->releaseTriangleMesh(*mesh);
}

int TreeContacts(NxScene &scene, const std::string &dir, int count)
{
    Tree::SetTextureFlip(true);
    Tree::SetNumWindMatrices(6);
    int hits = 0;
    unsigned kinds[3]{};
    double totalDistance = 0;
    for (int i = 0; i < count; ++i) {
        char file[64];
        sprintf_s(file, "/trees%04d.spt", i);
        std::unique_ptr<FILE, decltype(&fclose)> f(fopen((dir + file).c_str(), "rb"), fclose);
        check(f && fseek(f.get(), 0, SEEK_END) == 0, "Tree fixture");
        long size = ftell(f.get());
        check(size > 0 && size < 67108864, "Tree size");
        rewind(f.get());
        std::vector<unsigned char> data(size);
        check(fread(data.data(), 1, size, f.get()) == size_t(size), "Tree contents");
#ifdef _WIN64
        Tree tree;
#else
        dao_tree::RuntimeTree obj;
        Tree &tree = obj.Get();
#endif
        check(tree.LoadTree(data.data(), unsigned(size)), "Load collision tree");
        tree.SetBranchLightingMethod({});
        tree.SetLeafLightingMethod({});
        tree.SetFrondLightingMethod({});
        tree.SetBranchWindMethod({});
        tree.SetLeafWindMethod({});
        tree.SetFrondWindMethod({});
        tree.SetTreeSize(-1.f, -1.f);
        check(tree.Compute(nullptr, 1, true), "Compute collision tree");
        for (int j = 0; j < tree.GetNumCollisionObjects(); ++j) {
            float pos[3]{}, rot[3]{}, dim[3]{};
            Tree::ECollisionObjectType type{};
            tree.GetCollisionObject(j, type, pos, dim, rot);
            NxCapsuleShapeDesc capsule;
            NxBoxShapeDesc box;
            NxSphereShapeDesc sphere;
            NxShapeDesc *shape = nullptr;
            switch (type) {
            case Tree::CO_SPHERE: sphere.radius = dim[0]; shape = &sphere; break;
            case Tree::CO_CAPSULE: capsule.radius = dim[0]; capsule.height = dim[1]; shape = &capsule; break;
            case Tree::CO_BOX: box.dimensions = NxVec3(dim[0],dim[1],dim[2]); shape = &box; break;
            default: check(false, "Unsupported tree collision type"); break;
            }
            ++kinds[type];
            // One model at a time, unit scale and zero instance yaw. Keep
            // the per-shape position and XYZ rotations from the model.
            NxQuat qx(rot[0], NxVec3(1,0,0)), qy(rot[1], NxVec3(0,1,0)), qz(rot[2], NxVec3(0,0,1));
            shape->localPose.M.fromQuat(qx * qy * qz);
            shape->localPose.t = NxVec3(pos[0],pos[1],pos[2]);
            shape->group = 5;
            NxActorDesc actor;
            actor.shapes.pushBack(shape);
            check(actor.isValid(), "Tree collider descriptor");
            auto *instance = scene.createActor(actor);
            check(instance != nullptr, "Create tree collider");
            Step(scene);
            auto *expected = instance->getShapes()[0];
            NxBounds3 bounds;
            expected->getWorldBounds(bounds);
            NxVec3 center = expected->getGlobalPosition();
            NxRay ray(NxVec3(bounds.max.x + 1.0f, center.y, center.z), NxVec3(-1,0,0));
            NxRaycastHit result;
            auto *found = scene.raycastClosestShape(ray, NX_STATIC_SHAPES, result, 1u << 5);
            check(found == expected && std::isfinite(result.distance) && result.distance > 0, "Tree ray missed");
            totalDistance += result.distance;
            ++hits;
            scene.releaseActor(*instance);
        }
    }
    printf("Tree contacts %d, spheres %u capsules %u boxes %u, aggregate ray distance %.7f\n",
           hits, kinds[0], kinds[1], kinds[2], totalDistance);
    return hits;
}
} // namespace

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    try {
        Engine e;
        NxSceneDesc desc;
        desc.gravity = NxVec3(0,0,-9.81f);
        desc.simType = NX_SIMULATION_SW;
        auto *scene = e.sdk->createScene(desc);
        check(scene != nullptr, "Create scene");
        Dynamics(e, *scene);
        check(TreeContacts(*scene, argv[1], std::atoi(argv[2])) > 0, "No colliders tested");
        check(scene->getNbActors() == 0, "Unreleased actors");
        e.sdk->releaseScene(*scene);
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Motion test failed. %s\n", e.what());
        return 1;
    }
}
