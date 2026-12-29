#include "PCH/PhysicsPCH.h"
#include "EC/ITimer.h"
#include "GeodesicSphere.h"
#include "Multithreading/ScopedLock.h"
#include "Physics/ConvexShapePrototype.h"
#include "Physics/MemoryStream.h"
#include "Physics/MemoryStreamAdapters.h"
#include "Physics/MeshShapePrototype.h"
#include "Physics/PhysicsManager.h"
#include "Physics/PhysicsScene.h"
#include "Physics/PhysicsWorld.h"
#include "physics/debug.h"
#include "physics/mesh.h"
#include <algorithm>
#include <cstdio>

namespace Physics {
GeodesicSphere *GetGeodesicSphere()
{
    static GeodesicSphere sphere(2);
    return &sphere;
}

PhysicsManager::PhysicsManager() : mutex(true, 7), timer(new EC::ITimer())
{
    timer->Update(0);
}

PhysicsManager::~PhysicsManager() { delete timer; }

PhysicsManager *PhysicsManager::Get()
{
    static PhysicsManager instance;
    return &instance;
}

bool PhysicsManager::Initialize(bool, bool generateSphere)
{
    if (generateSphere) GetGeodesicSphere();
    if (!initialized) std::fprintf(stderr, "Campaign physics: Box3D\n");
    initialized = true;
    return true;
}

bool PhysicsManager::Shutdown()
{
    DisableDebugVisualization();
    initialized = false;
    return true;
}

bool PhysicsManager::Lock(bool wait) { return mutex.Lock(wait ? -1 : 0); }
bool PhysicsManager::Unlock() { return mutex.Unlock(); }
PhysicsWorld *PhysicsManager::CreateWorld() { return new PhysicsWorld; }
float PhysicsManager::DefaultWakeUpCounter() { return 20 * .02f; }

void PhysicsManager::GetMemoryFootprint(int *size, int *other)
{
    *size = sizeof(*this);
    *other = static_cast<int>(scenes.capacity() * sizeof(PhysicsScene *) +
                              debugLines.capacity() * sizeof(Vector3f) + debugColors.capacity() * sizeof(unsigned));
}

void PhysicsManager::EnableDebugVisualization(float distance) { debugScale = distance; }

void PhysicsManager::DisableDebugVisualization()
{
    debugScale = 0;
    debugLines.clear();
    debugColors.clear();
}

int PhysicsManager::GetSceneIndex(PhysicsScene *scene)
{
    const auto it = std::find(scenes.begin(), scenes.end(), scene);
    return it == scenes.end() ? -1 : static_cast<int>(it - scenes.begin());
}

void PhysicsManager::GetDebugRenderable(int index, unsigned *count, Vector3f **vertices, unsigned **colors)
{
    *count = 0;
    if (index < 0 || size_t(index) >= scenes.size() || !IsDebugVisualizationEnabled()) return;
    auto &scene = *scenes[index];
    Multithreading::ScopedLock lock(&scene.mutex, true);
    debugLines.clear();
    debugColors.clear();
    const Vector3f origin(debugOrigin);
    using dao::collision::Vec3;
    dao::collision::drawBounds(scene.simulation, {origin.x, origin.y, origin.z}, debugScale,
        [](void *self, Vec3 a, Vec3 b, unsigned color) {
            auto &out = *static_cast<PhysicsManager *>(self);
            out.debugLines.emplace_back(a.x, a.y, a.z);
            out.debugLines.emplace_back(b.x, b.y, b.z);
            out.debugColors.push_back(color);
        }, this);
    *vertices = debugLines.data();
    *colors = debugColors.data();
    *count = static_cast<unsigned>(debugColors.size());
}

bool PhysicsManager::CookTriangleMesh(MeshShapePrototype *mesh, MemoryStream *owner)
{
    if (!mesh || !owner) return false;
    try {
        auto data = dao::collision::packMesh(false, mesh->vertices, mesh->vertexCount, mesh->vertexStrideBytes,
            mesh->triangleIndices, mesh->triangleCount, mesh->indexSizeBytes, mesh->meshFlags & 1);
        owner->storeBuffer(data.data(), static_cast<unsigned>(data.size()));
        return true;
    } catch (const std::invalid_argument &) { return false; }
}

bool PhysicsManager::CookConvexMesh(ConvexShapePrototype *mesh, MemoryStream *owner)
{
    if (!mesh || !owner) return false;
    try {
        auto data = dao::collision::packMesh(true, mesh->points, mesh->numVertices, mesh->pointStrideBytes,
            mesh->triangles, mesh->numTriangles, mesh->triangleIndexStride, false);
        owner->storeBuffer(data.data(), static_cast<unsigned>(data.size()));
        return true;
    } catch (const std::invalid_argument &) { return false; }
}

void PhysicsManager::CheckCookedMesh(MemoryStream &stream, bool convex)
{
    const auto bytes = stream.MakeReadStream();
    try {
        dao::collision::decodeMesh(bytes.data, bytes.length, convex);
    } catch (const std::invalid_argument &e) {
        std::fprintf(stderr, "Invalid collision geometry: %s\n", e.what());
    }
}
} // namespace Physics
