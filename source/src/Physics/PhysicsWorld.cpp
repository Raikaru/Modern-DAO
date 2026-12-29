// The original translation unit of the object 0x00837090..0x00837640 (tools/tu_map.py), functions in exe order.

#include "PCH/PhysicsPCH.h"
#include "Port/PhysicsSettings.h"
#include "Physics/IPhysicsWorld.h"
#define NOMINMAX
#ifndef WIN32
#define WIN32
#endif
#ifndef DAO_ENGINE_BOX3D
#include <NxPhysics.h>
#endif
#include "Physics/PhysicsWorld.h"
#include "CClientOptions.h"
#include "Gff4/StructReader.h"
#include "Gff4/FieldIds.h"
#if defined(DAO_ENGINE_BOX3D) || defined(_WIN64)
#include "Physics/StaticPhysicsStream.h"
#endif
#include "Physics/PhysicsScene.h"
#include "Physics/PhysicsManager.h"
#include "Physics/PhysicsObject.h"
#include "Physics/ISimulatable.h"
#include "Physics/DebugLineBatch.h"
#include "EC/ITimer.h"
#include "ECBase/ECDynArray.h"
#include <limits>

extern CClientOptions *g_ClientOptions;

// FUNCTION: 0x00822B10
void Physics::PhysicsScene::LoadEnvStatPhys(Gff4::StructReader *in)
{
    if (g_ClientOptions->debugOptions.useOptimizedPhysics.Get())
    {
        Gff4::Field *gridField = FindField(*in, Gff4::FieldId::AreaGridArea);
        if (!gridField)
            return;
        Gff4::StructReader gridArea = in->GetStructField(gridField);
        Gff4::Field *physicsField = FindField(gridArea, Gff4::FieldId::EnvStatPhys);
        if (!physicsField)
            return;
        Gff4::StructReader staticPhysics = gridArea.GetStructField(physicsField);
        Gff4::StructReader::ListPointer list;
        void *data = 0;
        staticPhysics.GetListReaderById(&list, Gff4::FieldId::EnvStatPhysData);
        unsigned int offset = list.offset;
        if (list.data != 0 && offset != 0xffffffffu)
            data = Gff4::StructReader::ListPointer::EntriesAt<unsigned char>(list.data, offset);
#if defined(DAO_ENGINE_BOX3D) || (defined(_WIN64) && (NX_SDK_VERSION_NUMBER == 283 || NX_SDK_VERSION_NUMBER == 284))
        if (!data || list.Count() < 16 || StaticStream::Read(data) != list.Count())
            return;
#endif
        this->LoadStaticPhysics(data, false);
    }
}

// FUNCTION: 0x00837090 Physics::IPhysicsWorld::~IPhysicsWorld

// FUNCTION: 0x008370A0 Physics::IPhysicsWorld::`scalar deleting destructor'

// FUNCTION: 0x008370C0
void Physics::PhysicsWorld::BeginUpdate()
{
    updatePending = true;
    unk14 = 0;
    unk18 = 0;
    PhysicsManager::Get()->GetTimer()->Update(0.0f);
}

// FUNCTION: 0x008370F0
void Physics::PhysicsWorld::StepScene(Physics::PhysicsScene *scene)
{
    if (scene != 0 && this->updatePending)
    {
        scene->mutex.Lock(-1);
        scene->Simulate();
        scene->FetchResults();
        scene->PostFetchResults();
        scene->mutex.Unlock();
    }
}

// FUNCTION: 0x00837130
void Physics::PhysicsWorld::UpdateScene(IPhysicsScene *scene)
{
    StepScene(static_cast<PhysicsScene *>(scene));
    UpdateDebugLines(scene);
    this->updatePending = false;
}

// FUNCTION: 0x00837160
void Physics::PhysicsWorld::vfunction5(IPhysicsScene *scene, ISimulatable *obj)
{
    obj->AttachToPhysicsScene(scene);
}

// FUNCTION: 0x00837180
void Physics::PhysicsWorld::vfunction6(IPhysicsScene *scene, ISimulatable *obj)
{
    obj->DetachFromPhysicsScene(scene);
}

// FUNCTION: 0x008371A0
void Physics::PhysicsWorld::UpdateDebugLines(IPhysicsScene *scene)
{
    unsigned int cnt;
    Vector3f *a;
    unsigned int *b;
    Physics::PhysicsManager *mgr = Physics::PhysicsManager::Get();
    if (scene != 0 && mgr->IsDebugVisualizationEnabled())
    {
        mgr->Lock(1);
        Physics::DebugLineBatch *batch = Physics::DebugLineBatch::Get();
        batch->Clear();
        int idx = mgr->GetSceneIndex(static_cast<PhysicsScene *>(scene));
        if (idx >= 0)
        {
            cnt = 0;
            a = 0;
            b = 0;
            mgr->GetDebugRenderable(idx, &cnt, &a, &b);
            if (cnt > 0)
                batch->AddLines(cnt, a, b);
        }
        mgr->Unlock();
    }
}

// FUNCTION: 0x00837250
void Physics::PhysicsWorld::AddImpulseToAllActors(unsigned int index, float *impulse, float *position)
{
    scenes[index]->AddImpulseToAllActors(impulse, position);
}

// FUNCTION: 0x008372B0
void Physics::PhysicsWorld::AddRadialImpulse(unsigned int index, const float *position, float magnitude, float radius)
{
    scenes[index]->AddRadialImpulse(position, magnitude, radius);
}

// FUNCTION: 0x00837300
void Physics::PhysicsWorld::ReleaseScene(IPhysicsScene *scene)
{
    if (scene != 0)
    {
        delete scene;
    }
    scenes.RemoveValue(static_cast<PhysicsScene *>(scene));
}

// FUNCTION: 0x00837330
#ifndef DAO_ENGINE_BOX3D
Physics::PhysicsWorld::PhysicsWorld(NxPhysicsSDK *arg) : scenes(0)
{
    physicsSdk = arg;
    unk14 = 0;
    unk18 = 0;
    updatePending = false;
}
#endif

// FUNCTION: 0x008373A0
Physics::PhysicsWorld::~PhysicsWorld()
{
    scenes.DeleteAll(false);
}

// FUNCTION: 0x00837410
Physics::PhysicsScene *Physics::PhysicsWorld::CreateScene(bool flag)
{
#ifdef DAO_ENGINE_BOX3D
    auto *scene = new PhysicsScene(this, flag);
#else
    static const float s_maxTimestepSeconds = ::dao::port::physics::maxStep;
    NxScene *sdkScene;
    {
        NxSceneDesc desc;
        desc.gravity.x = 0.0f;
        desc.gravity.y = 0.0f;
        desc.gravity.z = ::dao::port::physics::gravity;
        desc.maxTimestep = s_maxTimestepSeconds;
        desc.maxIter = ::dao::port::physics::maxIterations;
        desc.flags = 0x40;

        PhysicsManager *mgr = PhysicsManager::Get();
        mgr->Lock(1);
        sdkScene = physicsSdk->createScene(desc);
        mgr = PhysicsManager::Get();
        mgr->Unlock();
    }
    NxMaterial *h = sdkScene->getMaterialFromIndex(0);
    h->setRestitution(::dao::port::physics::restitution);
    h->setStaticFriction(::dao::port::physics::friction);
    h->setDynamicFriction(::dao::port::physics::friction);

    PhysicsScene *scene = new PhysicsScene(sdkScene, this, flag);
    sdkScene->userData = scene;
#endif
    scenes.push_back(scene);
    return scene;
}

namespace
{
float DAT_00c39aec = std::numeric_limits<float>::infinity();
} // namespace

// FUNCTION: 0x00AD3840 `anonymous namespace'::`dynamic initializer for 'DAT_00c39aec''
