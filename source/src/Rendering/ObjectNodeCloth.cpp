// The original translation unit of the object 0x00563500..0x005657D0 (tools/tu_map.py), functions in exe order
// (tools/tu_restore.py).

#include "Graphics/Format.h"
#include "Graphics/PrimitiveType.h"
#include <d3d9.h>
#include "Quaternion.h"
#include "Multithreading/SynchSafePointer.h"
#include "GraphicsStructures/ObjectNodeCloth.h"
#include "Graphics/LockFlags.h"
#include "Graphics/ResourceUsage.h"
#include "Graphics/GraphicsDriver.h"
#include "D3DDriver/D3DGraphicsDriverManager.h"
#include "D3DDriver/D3DIndexStreamDriver.h"
#include "Graphics/VertexRenderStream.h"
#include "Graphics/ISceneInstance.h"
#include "EclipseGame.h"
#include "Eclipse/IGraphicsInternal.h"
#include "Graphics/MaterialObjectManager.h"
#include "GraphicsStructures/MeshChunk.h"
#include "GraphicsStructures/ObjectNodeClothBlueprint.h"
#include "GraphicsStructures/VertexElement.h"
#include "Physics/IPhysicsScene.h"
#include "Physics/PhysicsCloth.h"
#include "Physics/MeshFootprint.h"
#include "Physics/PhysicsObject.h"
#include "Physics/PhysicsScene.h"
#include "Renderer/VertexStreamList.h"
#include <algorithm>
#include <functional>
#include <limits.h>
#include <new>
#include <string.h>
#include <utility>
#include <vector>
#include "Graphics/IRenderableNode.h"
#include "ECBase/ECString.h"
#include "Graphics/Batch.h"
#include "Graphics/MaterialObjectInstance.h"
#include "GraphicsStructures/ObjectNode.h"
#include "Renderer/EclipseUmbraScene.h"
#include "GraphicsStructures/ObjectNodeMesh.h"
#include "Graphics/MaterialObject.h"
#include "Graphics/Material.h"
#include "Graphics/MaterialSemantic.h"
#include "Graphics/MaterialTechnique.h"
#include "Graphics/MaterialPass.h"
#include "Graphics/MaterialArtParameter.h"
#include "Graphics/MaterialArtTexture.h"
#include "ECBase/ECDynArray.h"
#include "ECMemory/ECMemory.h"

extern Eclipse::IGraphicsInternal *g_graphics;

namespace D3DDriver
{
unsigned int __cdecl VertexElementSizeOf(int type);

}

typedef GraphicsStructures::ObjectNodeCloth::VertexRange RangePair;

typedef ECBase::ECDynArray<RangePair> RangeVec;

// FUNCTION: 0x00564E30 ECBase::ECDynArray<GraphicsStructures::ObjectNodeCloth::VertexRange>::ECDynArray
// FUNCTION: 0x00564E90 ECBase::ECDynArray<GraphicsStructures::ObjectNodeCloth::VertexRange>::Resize(unsigned int)

static Physics::IPhysicsScene *GetClothScene(GraphicsStructures::Object *owner)
{
    Graphics::ISceneInstance *scene = owner ? owner->GetScene() : 0;
    return scene ? scene->GetPhysicsScene(0) : 0;
}

// FUNCTION: 0x00563500
void GraphicsStructures::ObjectNodeCloth::ClearPhysicsActor()
{
    physicsCloth = 0;
    // Detaching a node invalidates its CPU mesh immediately. A new scene
    // can re-use the node before the previous scene drains its queue.
    workingVertices = 0;
    simulationResultsPending = false;
    hasUploadedSimulationResults = false;
    simulationTransformChanged = false;
}

// FUNCTION: 0x00563510
void GraphicsStructures::ObjectNodeCloth::UpdateBonePalette()
{
    if (physicsCloth != 0)
    {
        Graphics::Batch *batch = GetDrawBatch();
        if (batch)
            batch->SetElementCount(*physicsCloth->meshData->numIndicesPtr);
    }
}

// FUNCTION: 0x00563550
bool GraphicsStructures::ObjectNodeCloth::SetRestMesh(Graphics::GraphicsDriver *driver, MeshChunk *prototype,
                                                      bool tearable)
{
    restMesh = prototype;
    this->tearable = tearable;
    return true;
}

// FUNCTION: 0x00563570
void GraphicsStructures::ObjectNodeCloth::EnableSimulation()
{
    if (physicsCloth)
        physicsCloth->ClearStatic();
    simulationEnabled = true;
}

// FUNCTION: 0x00563590
void GraphicsStructures::ObjectNodeCloth::DisableSimulation()
{
    if (physicsCloth)
        physicsCloth->SetStatic();
    simulationEnabled = false;
}

// FUNCTION: 0x005635B0
void GraphicsStructures::ObjectNodeCloth::SetWindEnabled(bool enabled)
{
    windEnabled = enabled;
    if (!enabled && physicsCloth != 0)
    {
        physicsCloth->ApplyWind(0.0f, 0.0f, 0.0f, false);
    }
}

// FUNCTION: 0x00563620
void GraphicsStructures::ObjectNodeCloth::SetWindSpace(int space)
{
    windSpace = space;
}

// FUNCTION: 0x00563630
void GraphicsStructures::ObjectNodeCloth::ReleaseMeshData(Physics::MeshFootprint *meshData)
{
    if (meshData != 0)
    {
        delete[] static_cast<char *>(meshData->verticesPosBegin);
        delete meshData->numVerticesPtr;
        delete[] meshData->indicesBegin;
        delete meshData->numIndicesPtr;
        delete[] meshData->parentIndicesBegin;
        delete meshData->numParentIndicesPtr;
        delete meshData;
        workingVertices = 0;
        simulationResultsPending = false;
        hasUploadedSimulationResults = false;
    }
}

// FUNCTION: 0x005636D0
void GraphicsStructures::ObjectNodeCloth::ReleaseRenderBuffers()
{
    if (!vertexBuffer && !indexBuffer)
        return;
    Graphics::GraphicsDriver *driver = Graphics::GetSubmitDriver();
    if (vertexBuffer != 0)
    {
        driver->DestroyStream(vertexBuffer);
        vertexBuffer = 0;
    }
    if (indexBuffer != 0)
    {
        driver->DestroyStream(indexBuffer);
        indexBuffer = 0;
    }
}

// FUNCTION: 0x00563720
void GraphicsStructures::ObjectNodeCloth::FreeVertexDeclaration()
{
    if (vertexDeclaration)
    {
        delete[] vertexDeclaration;
        vertexDeclaration = 0;
    }
}

// FUNCTION: 0x00563740
bool GraphicsStructures::ObjectNodeCloth::CreateMaterialInstance(const ECBase::ECString &materialName)
{
    if (materialInstance != 0)
    {
        delete materialInstance;
    }
    Graphics::MaterialObjectManager *manager = Graphics::MaterialObjectManager::Get();
    Graphics::MaterialObjectInstance *instance = manager->CreateInstance(materialName);
    materialInstance = instance;
    if (instance != 0)
    {
        return true;
    }
    return false;
}

// FUNCTION: 0x00564970
Math::Sphere *GraphicsStructures::ObjectNodeCloth::GetBoundingSphere()
{
    return GetClothBounds();
}

// FUNCTION: 0x00563780
Math::Sphere *GraphicsStructures::ObjectNodeCloth::GetClothBounds()
{
    return &clothBounds;
}

namespace GraphicsStructures
{
using namespace Graphics;

// FUNCTION: 0x00563790
int ObjectNodeMesh::GetVertexCount()
{
    Batch *batch = GetDrawBatch();
    int count = 0;
    if (batch != 0)
    {
        count = batch->GetVertexCount();
    }
    return count;
}

} // namespace GraphicsStructures

// FUNCTION: 0x005637B0
void GraphicsStructures::ObjectNodeCloth::UpdateWorldTransform(Math::Matrix4x4f *a, Math::Matrix4x4f *matrix,
                                                               Math::Matrix4x4f *c)
{
    ObjectNode::UpdateWorldTransform(a, matrix, c);
    if (!physicsCloth || !matrix)
    {
        return;
    }
    if (physicsCloth->IsDynamic() || simulationEnabled)
    {
        Physics::IPhysicsScene *simulation = GetClothScene(owner);
        if (!simulation || simulation->vfunction28())
        {
            return;
        }
    }
    Math::Matrix4x4f *world = matrix;
    if (memcmp(world, &simulationWorldMatrix, 64) != 0)
    {
        Math::Matrix4x4f copy;
        Math::Matrix4x4f inverse;
        Math::Matrix4x4f result;
        simulationWorldMatrix.InverseRigid(&inverse);
        copy = *world;
        // Exe quirk (0x005637B0): computes the delta matrix `result` and never uses it.
        Math::Matrix4x4f::Multiply(&result, &copy, &inverse);
        simulationWorldMatrix = copy;
        physicsCloth->ClearStatic();
        physicsCloth->WakeUp();
        simulationTransformChanged = true;
    }
}

// FUNCTION: 0x00563950
void GraphicsStructures::ObjectNodeCloth::Update()
{
    if (!physicsCloth)
        return;

    float scale;
    Math::Vector4f cameraOffset;
    Math::Vector4f windVector;
    Math::Vector4f position;

    physicsCloth->GetBoundingSphere(&clothBounds);
    if (boundSphere == 0)
    {
        boundSphere = new Math::Sphere;
    }
    *boundSphere = clothBounds;

    Graphics::ISceneInstance *scene = g_graphics ? g_graphics->GetCurrentScene() : 0;
    if (scene != 0)
    {
        cameraOffset.x = 0.0f;
        cameraOffset.y = 0.0f;
        cameraOffset.z = 0.0f;
        Graphics::ICamera *camera = scene->GetCamera();
        if (camera != 0)
        {
            camera->GetPosition(&cameraOffset.x);
            cameraOffset.v = _mm_sub_ps(cameraOffset.v, clothBounds.center.v);
            scale = cameraOffset.y * cameraOffset.y + cameraOffset.x * cameraOffset.x + cameraOffset.z * cameraOffset.z;
            if (s_updateDistanceSq < scale)
            {
                beyondUpdateDistance = true;
            }
            else
            {
                beyondUpdateDistance = false;
            }
        }
    }

    ObjectNode *node = this;
    if (umbraBlock)
        node->UpdateUmbraObjectBounds(umbraBlock->object);
    scale = clothBounds.radius;
    const Math::Vector4f scaleVector(scale, scale, scale);
    Math::Matrix4x4f::FromQuaternionTranslationScale(&windWorldMatrix, &Quaternion::UnitW()->x, &clothBounds.center.x,
                                                     &scaleVector.x);

    if (!simulationEnabled)
    {
        if (simulationTransformChanged)
        {
            physicsCloth->PutToSleep();
            physicsCloth->SetStatic();
            simulationResultsPending = true;
            simulationTransformChanged = false;
        }
        return;
    }

    Physics::IPhysicsScene *simulation = GetClothScene(owner);
    if (!simulation)
        return;
    if (!simulation->vfunction28())
    {
        simulationResultsPending = true;
        simulationEnabled = false;
        return;
    }

    if ((owner->GetFlags() & 0x20) == 0 || !simulateGate || unk5B0 || beyondUpdateDistance)
    {
        if (physicsCloth->IsDynamic())
        {
            physicsCloth->SetStatic();
        }
        return;
    }
    if (!physicsCloth->IsDynamic())
    {
        physicsCloth->WakeUp();
        physicsCloth->ClearStatic();
    }
    owner->placeChanged = true;
    owner->transformsPending = true;

    if (!(*physicsCloth->meshData->numIndicesPtr > 0))
    {
        return;
    }
    if (!windEnabled || !scene)
    {
        simulationResultsPending = true;
        return;
    }

    windDeltaTime = static_cast<float>(g_graphics->sceneTime * 0.0010000000474974513);
    position.x = 0.0f;
    position.y = 0.0f;
    position.z = 0.0f;
    position.w = 1.0f;
    node->GetWorldTranslation(&position.x);
    ClothWind *clothWind = &wind;
    clothWind->Update(windDeltaTime, cameraOffset.FromHomogeneous(&position));
    clothWind->GetWindVector(&windVector.x);
    if (windSpace == 1)
    {
        Quaternion orientation = owner->GetOrientation();
        Math::Vector4f rotatedWind;
        windVector.v = Quaternion::RotateVector(&rotatedWind, &orientation, &windVector)->v;
    }
    physicsCloth->ApplyWind(windVector.x, windVector.y, windVector.z, true);
    simulationResultsPending = true;
}

// FUNCTION: 0x00563D60
bool GraphicsStructures::ObjectNodeCloth::CreateRenderBuffers(Physics::MeshFootprint *meshData)
{
    ReleaseRenderBuffers();
    if (meshData && meshData->verticesPosBegin && meshData->verticesNormalBegin && meshData->indicesBegin &&
        vertexStride != 0)
    {
        vertexBuffer = 0;
        indexBuffer = 0;
        D3DDriver::D3DGraphicsDriverManager *mgr = D3DDriver::D3DGraphicsDriverManager::Get();
        Graphics::GraphicsDriver *dev = mgr ? mgr->GetCurrentDriver() : 0;
        if (!dev)
            return false;
        vertexBuffer = dev->CreateVertexStream(0, meshData->maxVertices * vertexStride,
                                               Graphics::UsageDynamic | Graphics::UsageWriteOnly, 1, 0, 0);
        indexBuffer = dev->CreateIndexStream(
            0, meshData->maxIndices * 4, Graphics::UsageDynamic | Graphics::UsageWriteOnly, Graphics::IndexFormat32);
        if (indexBuffer != 0 && vertexBuffer != 0)
        {
            return true;
        }
        ReleaseRenderBuffers();
    }
    return false;
}

// FUNCTION: 0x00563E20
bool GraphicsStructures::ObjectNodeCloth::BuildVertexDeclaration(VertexElement *vertexElements)
{
    FreeVertexDeclaration();
    if (!vertexElements)
        return false;
    unsigned int count = CountVertexElements(vertexElements);
    if (count < 2)
        return false;
    vertexDeclaration = new VertexElement[count];
    if (vertexDeclaration == 0)
    {
        return false;
    }
    memcpy(vertexDeclaration, vertexElements, count * sizeof(VertexElement));
    if (count - 1 > 0)
    {
        unsigned int nextElement = 1;
        for (unsigned int offset = 0; offset < count - 1; ++offset)
        {
            if (vertexDeclaration[offset].usage == 0 || vertexDeclaration[offset].usage == 3)
            {
                int diff = D3DDriver::VertexElementSizeOf(vertexDeclaration[offset].type) -
                           D3DDriver::VertexElementSizeOf(D3DDECLTYPE_FLOAT3);
                vertexDeclaration[offset].type = D3DDECLTYPE_FLOAT3;
                if (nextElement < count)
                {
                    unsigned int remaining = count - nextElement;
                    unsigned int next = offset + 1;
                    do
                    {
                        VertexElement *element = vertexDeclaration + next;
                        if (element->stream != -1)
                        {
                            element->offset -= diff;
                        }
                        ++next;
                        --remaining;
                    } while (remaining != 0);
                }
            }
            ++nextElement;
        }
    }
    return true;
}

// FUNCTION: 0x00563F80
void GraphicsStructures::ObjectNodeCloth::CollectResourceFootprint(Graphics::MemoryFootprintTally *visitor)
{
    Graphics::MemoryFootprintTally *tally = visitor;
    unsigned int saved = tally->flags;
    tally->flags = 0x10;
    ObjectNode::CollectResourceFootprint(visitor);
    if (vertexBuffer != 0)
    {
        vertexBuffer->CollectResourceFootprint(tally);
    }
    if (indexBuffer != 0)
    {
        indexBuffer->CollectResourceFootprint(tally);
    }
    tally->flags = saved;
}

// FUNCTION: 0x005641B0
bool GraphicsStructures::ObjectNodeCloth::CopyParentVertexData()
{
    if (!physicsCloth || !workingVertices)
        return false;
    Physics::MeshFootprint *mesh = physicsCloth->meshData;
    if (mesh->parentIndicesBegin)
    {
        unsigned int numVertices = *mesh->numVerticesPtr;
        if (numVertices <= restVertexCount)
            return true;
        if (!mesh->numParentIndicesPtr || numVertices > *mesh->numParentIndicesPtr ||
            numVertices > mesh->maxParentIndices || numVertices > mesh->maxVertices)
            return false;
        for (unsigned int v = restVertexCount; v < numVertices; ++v)
        {
            unsigned int parent = mesh->parentIndicesBegin[v];
            if (parent >= numVertices)
                return false;
            if (parent == v)
                continue;
            char *src = workingVertices + parent * vertexStride;
            char *dst = workingVertices + v * vertexStride;
            unsigned int rangeCount = uvRanges.size();
            for (unsigned int i = 0; i < rangeCount; ++i)
            {
                memcpy(dst + uvRanges[i].first, src + uvRanges[i].first, uvRanges[i].second);
            }
        }
        restVertexCount = numVertices;
    }
    return true;
}

static inline void *GetShadowForUpload(Graphics::RenderStream *stream, unsigned int size)
{
    stream->lockState.offset = 0;
    stream->lockState.size = size;
    stream->lockState.flags = Graphics::LockDiscard;
    return stream->GetShadowCopy();
}

// FUNCTION: 0x00564300
void GraphicsStructures::ObjectNodeCloth::UploadSimulationResults()
{
    if (!physicsCloth || !workingVertices || !vertexBuffer || !indexBuffer)
        return;
    if (*physicsCloth->meshData->numIndicesPtr > 0)
    {
        if (!CopyParentVertexData())
            return;
        D3DDriver::D3DGraphicsDriverManager *manager = D3DDriver::D3DGraphicsDriverManager::Get();
        Graphics::GraphicsDriver *driver = manager ? manager->GetCurrentDriver() : 0;
        if (!driver)
            return;

        unsigned int vertexBytes = *physicsCloth->meshData->numVerticesPtr * vertexStride;
        void *dst = GetShadowForUpload(vertexBuffer, vertexBytes);
        if (dst)
            memcpy(dst, workingVertices, vertexBytes);
        dst = driver->LockBuffer(vertexBuffer, 0, 0, Graphics::LockDiscard);
        if (!dst)
            return;
        memcpy(dst, workingVertices, vertexBytes);
        driver->UnlockBuffer(vertexBuffer);

        unsigned int indexBytes = *physicsCloth->meshData->numIndicesPtr * 4;
        dst = GetShadowForUpload(indexBuffer, indexBytes);
        if (dst)
            memcpy(dst, physicsCloth->meshData->indicesBegin, indexBytes);
        dst = driver->LockBuffer(indexBuffer, 0, 0, Graphics::LockDiscard);
        if (!dst)
            return;
        memcpy(dst, physicsCloth->meshData->indicesBegin, indexBytes);
        driver->UnlockBuffer(indexBuffer);

        hasUploadedSimulationResults = true;
        simulationResultsPending = false;
    }
}

// FUNCTION: 0x00564700
void GraphicsStructures::ObjectNodeCloth::Render(Renderer::RenderContext *context)
{
    if (simulationResultsPending)
    {
        UploadSimulationResults();
    }
    if (hasUploadedSimulationResults && materialInstance && GetDrawBatch())
    {
        UpdateBonePalette();
        materialInstance->Render(GetDrawBatch(), context, instanceCount);
    }
}

// FUNCTION: 0x00564760
void GraphicsStructures::ObjectNodeCloth::RenderPasses(Renderer::RenderContext *context, Graphics::MaterialPass *pass,
                                                       unsigned int index)
{
    if (simulationResultsPending)
    {
        UploadSimulationResults();
    }
    if (hasUploadedSimulationResults && materialInstance && GetDrawBatch())
    {
        materialInstance->RenderPasses(GetDrawBatch(), context, instanceCount, pass, index);
    }
}

// FUNCTION: 0x00564810
GraphicsStructures::ObjectNodeCloth::~ObjectNodeCloth()
{
    if (physicsCloth != 0)
    {
        physicsCloth->simulatableNode = 0;
    }
    ObjectNode::ReleaseDrawBatch();
    ReleaseRenderBuffers();
    FreeVertexDeclaration();
}

// FUNCTION: 0x00564940
int GraphicsStructures::ObjectNodeCloth::GetKind()
{
    return 10;
}

namespace GraphicsStructures
{
// FUNCTION: 0x00564950
int ObjectNodeMesh::GetRoomId()
{
    return GetAssignedRoomId();
}

} // namespace GraphicsStructures

// FUNCTION: 0x00564980
Math::Matrix4x4f *GraphicsStructures::ObjectNodeCloth::GetWorldMatrix()
{
    return Math::Matrix4x4f::GetIdentity();
}

// FUNCTION: 0x00564EB0
GraphicsStructures::ObjectNodeCloth::ObjectNodeCloth(Object *owner, ObjectNodeBlueprint *blueprint)
    : ObjectNode(owner, blueprint), blueprintFlag(false), physicsCloth(0), restMesh(0), tearable(false), uvRanges(0),
      vertexDeclaration(0), simulationWorldMatrix(Math::Matrix4x4f::GetIdentity()->m), vertexStride(0),
      simulationResultsPending(false), hasUploadedSimulationResults(false), simulateGate(true), simulationEnabled(true),
      simulationTransformChanged(false), workingVertices(0), restVertexCount(0), vertexBuffer(0), indexBuffer(0),
      windEnabled(false), windSpace(1), windWorldMatrix(Math::Matrix4x4f::GetIdentity()->m), unk5B0(false),
      beyondUpdateDistance(false), windDeltaTime(0.0f)
{
    if (GetEclipseGame() != 0)
    {
        if (GetEclipseGame()->forceFullDetail != 0)
        {
            s_updateDistanceSq = 2147483648.0f;
        }
    }
}

// FUNCTION: 0x005650E0
bool GraphicsStructures::ObjectNodeCloth::CreateDrawBatch(Physics::MeshFootprint *meshData)
{
    ObjectNode::ReleaseDrawBatch();
    if (meshData != 0 && vertexBuffer != 0 && indexBuffer != 0)
    {
        Renderer::VertexStreamEntry elem;
        elem.stream = vertexBuffer;
        elem.number = 0;
        elem.byteOffset = 0;
        elem.stride = meshData->verticesPosByteStride;
        ECBase::ECDynArray<Renderer::VertexStreamEntry> streams(0);
        streams.push_back(elem);
        D3DDriver::D3DGraphicsDriverManager *manager = D3DDriver::D3DGraphicsDriverManager::Get();
        Graphics::GraphicsDriver *device = manager ? manager->GetCurrentDriver() : 0;
        if (!device)
            return false;
        drawBatch = device->CreateIndexedBatch(indexBuffer, &streams, 0, Graphics::PrimitiveTriangleList, 0, 0, 0,
                                               vertexDeclaration, meshData->maxVertices, 0, 1);
        return drawBatch != 0;
    }
    return false;
}

// FUNCTION: 0x005651F0
void GraphicsStructures::ObjectNodeCloth::CollectVertexRanges(VertexElement *elements, int *outOffset, RangeVec *ranges)
{
    if (outOffset != 0)
    {
        *outOffset = -1;
    }

    bool found = false;
    for (VertexElement *element = elements; element->stream != -1; ++element)
    {
        if (element->usage == D3DDECLUSAGE_NORMAL)
        {
            if (!found)
            {
                if (outOffset)
                    *outOffset = element->offset;
                found = true;
            }
        }
        else if (element->usage == D3DDECLUSAGE_TEXCOORD && element->stream == 0)
        {
            RangePair range;
            range.second = D3DDriver::VertexElementSizeOf(element->type);
            range.first = element->offset;
            ranges->push_back(range);
        }
    }

    if (ranges->size() > 0)
    {
        std::sort(ranges->begin(), ranges->end(), std::less<RangePair>());
        for (unsigned int i = 0; i + 1 < ranges->size();)
        {
            if ((*ranges)[i + 1].first == (*ranges)[i].first + (*ranges)[i].second)
            {
                (*ranges)[i].second += (*ranges)[i + 1].second;
                ranges->VectorEraseAt(i + 1);
            }
            else
                ++i;
        }
    }
}

static inline GraphicsStructures::VertexElement *GetVertexElements(const GraphicsStructures::MeshChunk &mesh)
{
    return mesh.vertexElements;
}

// FUNCTION: 0x005653A0
Physics::MeshFootprint *GraphicsStructures::ObjectNodeCloth::CreateMeshData()
{
    int normalOffset;
    if (!restMesh || restMesh->vertexCount < 3 || restMesh->indexCount < 3 ||
        !BuildVertexDeclaration(GetVertexElements(*restMesh)))
    {
        return 0;
    }

    vertexStride = GetVertexStride(vertexDeclaration);
    uvRanges.Resize(0);
    {
        int collectedOffset;
        CollectVertexRanges(vertexDeclaration, &collectedOffset, &uvRanges);
        normalOffset = collectedOffset;
    }

    unsigned int restCount = restMesh->vertexCount;
    if (normalOffset < 0 || vertexStride < 3 * sizeof(float) ||
        static_cast<unsigned>(normalOffset) > vertexStride - 3 * sizeof(float) ||
        restCount > UINT_MAX / vertexStride / (tearable ? 2 : 1) ||
        restMesh->indexCount > UINT_MAX / sizeof(unsigned int))
        return 0;

    RangeVec srcRanges(0);
    CollectVertexRanges(GetVertexElements(*restMesh), 0, &srcRanges);
    unsigned int srcStride = GetVertexStride(GetVertexElements(*restMesh));
    if (srcRanges.size() != uvRanges.size() || (srcRanges.size() && !restMesh->vertexData))
        return 0;
    for (unsigned int r = 0; r < srcRanges.size(); ++r)
    {
        if (srcRanges[r].second != uvRanges[r].second || srcRanges[r].first > srcStride ||
            srcRanges[r].second > srcStride - srcRanges[r].first || uvRanges[r].first > vertexStride ||
            uvRanges[r].second > vertexStride - uvRanges[r].first)
            return 0;
    }

    unsigned int maxVertices = ((tearable != 0) + 1) * restCount;
    unsigned int bytes = vertexStride * maxVertices;
    Physics::MeshFootprint *meshData = new Physics::MeshFootprint;
    if (!meshData)
        return 0;
    workingVertices = new char[bytes];
    if (!workingVertices)
    {
        delete meshData;
        return 0;
    }
    memset(workingVertices, 0, bytes);

    meshData->verticesPosBegin = workingVertices;
    meshData->verticesNormalBegin = workingVertices + normalOffset;
    meshData->verticesPosByteStride = vertexStride;
    meshData->verticesNormalByteStride = vertexStride;
    meshData->maxVertices = maxVertices;
    meshData->numVerticesPtr = new unsigned int(0);

    unsigned int indexCount = restMesh->indexCount;
    meshData->indicesBegin = new unsigned int[indexCount];
    meshData->indicesByteStride = sizeof(unsigned int);
    meshData->maxIndices = indexCount;
    meshData->numIndicesPtr = new unsigned int(0);

    if (!meshData->numVerticesPtr || !meshData->indicesBegin || !meshData->numIndicesPtr)
    {
        ReleaseMeshData(meshData);
        return 0;
    }

    if (tearable)
    {
        meshData->parentIndicesBegin = new unsigned int[maxVertices];
        meshData->parentIndicesByteStride = sizeof(unsigned int);
        meshData->maxParentIndices = maxVertices;
        meshData->numParentIndicesPtr = new unsigned int(0);
        if (meshData->parentIndicesBegin == 0 || meshData->numParentIndicesPtr == 0)
        {
            ReleaseMeshData(meshData);
            return 0;
        }
    }

    char *dst = workingVertices;
    const char *src = restMesh->vertexData;
    unsigned int copyCount = uvRanges.size() ? restCount : 0;
    for (unsigned int v = 0; v < copyCount; ++v)
    {
        unsigned int rangeCount = uvRanges.size();
        for (unsigned int r = 0; r < rangeCount; ++r)
        {
            memcpy(dst + uvRanges[r].first, src + srcRanges[r].first, srcRanges[r].second);
        }
        dst += vertexStride;
        src += srcStride;
    }

    restVertexCount = restMesh->vertexCount;
    *meshData->numVerticesPtr = 0;
    *meshData->numIndicesPtr = 0;
    return meshData;
}

// FUNCTION: 0x00565740
void GraphicsStructures::ObjectNodeCloth::CreatePhysicsActors(Physics::PhysicsObject *physicsObject)
{
    if (!physicsObject || !blueprint || !owner || physicsCloth)
        return;
    ObjectNode::CreatePhysicsActors(physicsObject);
    ObjectNode::ReleaseDrawBatch();
    ReleaseRenderBuffers();
    FreeVertexDeclaration();
    ObjectNodeClothBlueprint *clothBlueprint = blueprint->GetClothBlueprint();
    if (!clothBlueprint || !clothBlueprint->clothDesc)
        return;

    Physics::MeshFootprint *meshData = CreateMeshData();
    if (!meshData || !CreateRenderBuffers(meshData) || !CreateDrawBatch(meshData))
    {
        ReleaseMeshData(meshData);
        ReleaseRenderBuffers();
        FreeVertexDeclaration();
        return;
    }

    // CreateCloth consumes meshData even if the provider rejects the mesh.
    physicsCloth = physicsObject->CreateCloth(clothBlueprint->clothDesc, GetName(), meshData);
    if (!physicsCloth)
    {
        ClearPhysicsActor();
        ObjectNode::ReleaseDrawBatch();
        ReleaseRenderBuffers();
        FreeVertexDeclaration();
        return;
    }
    if (!simulationEnabled)
        physicsCloth->SetStatic();
    // Some providers publish vertices immediately, others after the first step.
    if (*meshData->numIndicesPtr)
    {
        physicsCloth->GetBoundingSphere(&clothBounds);
        simulationResultsPending = true;
    }
}

float GraphicsStructures::ObjectNodeCloth::s_updateDistanceSq = 10000.0f;

// Overrides with the same code as a sibling class's (the linker folded each pair).
namespace GraphicsStructures
{
using namespace Graphics;
IRenderable *GraphicsStructures::ObjectNodeCloth::GetOwnerRenderable()
{
    return owner;
}

Graphics::IBaseObject *GraphicsStructures::ObjectNodeCloth::GetOwnerObject()
{
    return owner;
}

int GraphicsStructures::ObjectNodeCloth::GetPrimitiveCount()
{
    Batch *batch = GetDrawBatch();
    int count = 0;
    if (batch != 0)
    {
        count = batch->GetPrimitiveCount();
    }
    return count;
}

Graphics::MaterialObjectInstance *GraphicsStructures::ObjectNodeCloth::GetMaterialInstance()
{
    return materialInstance;
}

int GraphicsStructures::ObjectNodeCloth::GetVertexCount()
{
    Batch *batch = GetDrawBatch();
    int count = 0;
    if (batch != 0)
    {
        count = batch->GetVertexCount();
    }
    return count;
}

int GraphicsStructures::ObjectNodeCloth::GetRoomId()
{
    return GetAssignedRoomId();
}

bool GraphicsStructures::ObjectNodeCloth::RemoveTextureParameter(ECBase::ECString *name)
{
    MaterialObjectInstance *instance = materialInstance;
    if (instance != 0)
    {
        instance->RemoveTextureParameter(name);
    }
    return true;
}

ECBase::ECString *GraphicsStructures::ObjectNodeCloth::GetName()
{
    return ObjectNode::GetName();
}

} // namespace GraphicsStructures
// the exe folds this trivial body with Stub::ReturnTrue (0x004137C0)
bool GraphicsStructures::ObjectNodeCloth::IsMultiPass()
{
    return 1;
}

// folded in the exe with GraphicsStructures::ObjectNodeCloth::GetWorldMatrix (0x00564980)
Math::Matrix4x4f *GraphicsStructures::ObjectNodeCloth::GetModelWorldMatrix()
{
    return Math::Matrix4x4f::GetIdentity();
}

// folded in the exe with Graphics::MaterialTechnique::GetPasses (0x0050FC90)
Renderer::LightStateOwner *GraphicsStructures::ObjectNodeCloth::GetLightState()
{
    return &lightState;
}
