#pragma once
#include "Physics/IPhysicsManager.h"
#include "Multithreading/Mutex.h"
#include "Math/Vector3f.h"
#include <vector>

namespace EC { class ITimer; }
namespace Physics {
class PhysicsWorld;
class PhysicsScene;
class MemoryStream;
class MeshShapePrototype;
class ConvexShapePrototype;
class ClothMeshPrototype;

class PhysicsManager final : public IPhysicsManager {
  public:
    PhysicsManager();
    ~PhysicsManager() override;
    static PhysicsManager *Get();
    void GetMemoryFootprint(int *, int *) override;
    bool Lock(bool);
    bool Unlock();
    bool Initialize(bool, bool);
    bool Shutdown();
    PhysicsWorld *CreateWorld();
    EC::ITimer *GetTimer() { return timer; }
    static float DefaultWakeUpCounter();
    void CheckCookedMesh(MemoryStream &, bool);
    bool CookConvexMesh(ConvexShapePrototype *, MemoryStream *);
    bool CookTriangleMesh(MeshShapePrototype *, MemoryStream *);
    bool CookClothMesh(ClothMeshPrototype *, MemoryStream *);
    void EnableDebugVisualization(float);
    void DisableDebugVisualization();
    bool IsDebugVisualizationEnabled() { return debugScale != 0; }
    void GetDebugRenderable(int, unsigned *, Vector3f **, unsigned **);
    unsigned int GetNbScenes() { return static_cast<unsigned>(scenes.size()); }
    int GetSceneIndex(PhysicsScene *);
    void SetDebugRenderOrigin(const __m128 *v) { debugOrigin = *v; }
    std::vector<PhysicsScene *> scenes;

  private:
    Multithreading::Mutex mutex;
    EC::ITimer *timer;
    float debugScale = 0;
    __m128 debugOrigin{};
    std::vector<Vector3f> debugLines;
    std::vector<unsigned> debugColors;
    bool initialized = false;
};
} // namespace Physics
