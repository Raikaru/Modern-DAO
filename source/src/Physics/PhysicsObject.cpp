// The original translation unit of the object 0x00838E80..0x0083A0A0 (tools/tu_map.py), functions in exe order
// (tools/tu_restore.py).

#include "PCH/PhysicsPCH.h"
#if defined(_WIN32) && !defined(WIN32)
#define WIN32
#endif

#include "Physics/PhysicsObject.h"
#include "GraphicsStructures/ClothDescription.h"
#include "Multithreading/ScopedLock.h"
#include "Physics/ISimulatable.h"
#include "Physics/ISimulatableNode.h"
#include "Physics/MeshFootprint.h"
#include "ECBase/ECString.h"
#include "Quaternion.h"
#include "Physics/ShapePrototype.h"
#include "Physics/MaterialPrototype.h"
#include "Physics/PhysicsCloth.h"
#include "Physics/PhysicsScene.h"
#include "CClientExoApp.h"

#include <ctype.h>

// FUNCTION: 0x0081CCE0
int Physics::MaterialPrototype::IsAnisotropic()
{
    return materialFlags & 1;
}

// FUNCTION: 0x0081CCF0
Physics::MaterialPrototype::MaterialPrototype()
    : dynamicFriction(0.0f), staticFriction(0.0f), restitution(0.0f), dynamicFrictionV(0.0f), staticFrictionV(0.0f),
      anisotropyDirection(1.0f, 0.0f, 0.0f), restitutionCombineMode(InitInts())
{
    name.Assign(L"BADNAME");
}

// FUNCTION: 0x0082B8D0
Physics::PhysicsObject::PhysicsObject(PhysicsScene *scene, ISimulatable *owner)
    : IPhysicsObject(), actors((this->scene = scene, 0)), cloths(0), owner(owner)
{
    buildState = 0;
}

// FUNCTION: 0x0082B950
Physics::PhysicsActor *Physics::PhysicsObject::FindActorBySimulatableNodeName(const ECBase::ECString *name)
{
    ISimulatableNode *found = owner->FindSimulatableNodeByName(name);
    return found ? found->GetPhysicsActor() : nullptr;
}

// FUNCTION: 0x0082B970 Physics::PhysicsObject::`scalar deleting destructor'

// FUNCTION: 0x00838FF0
int Physics::PhysicsObject::HasActorsOrCloths()
{
    return actors.InlineSize() != 0 || cloths.InlineSize() != 0;
}

// FUNCTION: 0x00839020
void Physics::PhysicsObject::CreateJoints()
{
    unsigned n = actors.size();
    for (unsigned i = 0; i < n; ++i)
        actors[i]->CreateJoints();
}

// FUNCTION: 0x00839080
int Physics::PhysicsObject::GetGroupsMask()
{
    unsigned n = actors.size();
    int r = 0;
    unsigned i = 0;
    while (i < n)
    {
        r = actors[i]->GetGroupsMask();
        if (r != 0)
            break;
        ++i;
    }
    return r;
}

// FUNCTION: 0x008390E0
unsigned int Physics::PhysicsObject::GetCombinedGroupsMask()
{
    unsigned int n = actors.InlineSize();
    unsigned int mask = 0;
    for (unsigned int i = 0; i < n; ++i)
    {
        mask |= actors[i]->GetGroupsMask();
    }
    return mask;
}

// FUNCTION: 0x00839140
void Physics::PhysicsObject::CreateTriggerShapes(float radius)
{
    unsigned count = actors.size();
    for (unsigned i = 0; i < count; ++i)
        actors[i]->CreateTriggerShapes(radius);
}

// FUNCTION: 0x008391A0
Physics::ShapeRef Physics::PhysicsObject::FindShapeByName(ECBase::ECString *name)
{
    ShapeRef result;
    unsigned count = actors.size();
    for (unsigned i = 0; i < count; ++i)
    {
        PhysicsActor *&actor = actors[i];
        result.ptr = actor->FindShapeByName(name).Get();
        if (result.ptr)
            break;
    }
    return result;
}

// FUNCTION: 0x00839220
void Physics::PhysicsObject::GetMemoryFootprint(int *bytes, int *other)
{
    int *out = bytes;
    *out = 0;
    *other = 0;
    *out += sizeof(*this);
    int n = actors.size();
    for (int i = 0; i < n; ++i)
    {
        int size, cur;
        actors[i]->GetMemoryFootprint(&size, &cur);
        *out = size + *out;
        *other = cur + *other;
    }
}

// FUNCTION: 0x008392B0
Physics::PhysicsActor *Physics::PhysicsObject::FindActorByName(const ECBase::ECString &name)
{
    for (unsigned int i = 0; i < actors.InlineSize(); ++i)
    {
        if (actors[i]->GetName()->operator==(name))
            return actors[i];
    }
    return 0;
}

// FUNCTION: 0x00839340
void Physics::PhysicsObject::SetRoomId(int roomId)
{
    unsigned i = 0;
    while (i < actors.InlineSize())
    {
        actors[i]->SetRoomId(roomId);
        ++i;
    }
}

// FUNCTION: 0x008393B0
void Physics::PhysicsObject::SetPosition(float *pos)
{
    if (!actors.IsEmpty())
    {
        PhysicsActor **it = actors.Begin();
        while (it != actors.End())
        {
            if (!(*it)->IsKinematic())
                (*it)->SetGlobalPosition(pos);
            ++it;
        }
    }
}

// FUNCTION: 0x00839470
void Physics::PhysicsObject::SetOrientation(const Quaternion *q, Quaternion *other)
{
    ECBase::ECDynArray<PhysicsActor *> &v = actors;
    if (!v.IsEmpty())
    {
        Quaternion r;
        {
            Quaternion conj;
            Quaternion::Multiply(&r, *q, *other->Conjugate(&conj));
        }

        r.Normalize();
        PhysicsActor **it = v.Begin();
        while (it != v.End())
        {
            if (!(*it)->IsKinematic())
                (*it)->SetGlobalOrientation(&r);
            ++it;
        }
    }
}

// FUNCTION: 0x00839560
void Physics::PhysicsObject::CreateLinkedObjects()
{
    PhysicsActor **it = actors.Begin();
    while (it != actors.End())
    {
        (*it)->CreateLinkedObjects();
        ++it;
    }
}

// FUNCTION: 0x00839600
void Physics::PhysicsObject::AttachCloths()
{
    PhysicsCloth **it = cloths.Begin();
    while (it != cloths.End())
    {
        (*it)->AttachToShapes();
        ++it;
    }
}

// FUNCTION: 0x008396A0
void Physics::PhysicsObject::SetKinematic()
{
    PhysicsActor **it = actors.Begin();
    while (it != actors.End())
    {
        (*it)->SetKinematic(true);
        ++it;
    }
}

// FUNCTION: 0x00839740
void Physics::PhysicsObject::SetDynamic()
{
    PhysicsActor **it = actors.Begin();
    while (it != actors.End())
    {
        if ((*it)->Slot32() != 1)
            (*it)->SetKinematic(false);
        ++it;
    }
}

// FUNCTION: 0x008397F0
void Physics::PhysicsObject::AddGroupsMaskBits(unsigned int bits)
{
    PhysicsActor **it = actors.Begin();
    while (it != actors.End())
    {
        (*it)->SetGroupsMaskBits(bits, true);
        ++it;
    }
}

// FUNCTION: 0x008398A0
void Physics::PhysicsObject::SetGroupsMask(unsigned int mask)
{
    Physics::PhysicsActor **begin;
    Physics::PhysicsActor **end;
    actors.GetRange(&begin, &end);
    Physics::PhysicsActor **it = begin;
    Physics::PhysicsActor **last = end;
    for (; it != last; ++it)
        (*it)->SetGroupsMask(mask);
}

// a character, or 0 past the end (the inline read the exe has: index against
// the length, then the buffer)
static inline wchar_t CharAt(const ECBase::ECString &s, unsigned i)
{
    if (i <= s.size())
        return s.c_str()[i];
    return 0;
}

// FUNCTION: 0x008398F0
Physics::PhysicsActor *Physics::PhysicsObject::FindActorByLooseName(const ECBase::ECString &name)
{
    for (ECBase::ECDynArray<PhysicsActor *>::iterator it = actors.begin(); it != actors.end(); ++it)
    {
        const ECBase::ECString &a = *(*it)->GetName();
        unsigned len = name.size();
        if (len == a.size() && len != 0)
        {
            bool matched = true;
            for (unsigned i = 0; i < len; ++i)
            {
                if (CharAt(a, i) != CharAt(name, i))
                {
                    if (i + 1 == len || CharAt(a, i + 1) != L'.' || CharAt(name, i + 1) != L'.' ||
                        !isdigit(CharAt(a, i)) || !isdigit(CharAt(name, i)))
                    {
                        matched = false;
                        break;
                    }
                }
            }
            if (matched)
                return *it;
        }
    }
    return 0;
}

// From
// src/Physics/0x00839AE0_Physics_PhysicsObject_DisableCollisionsBetweenActors.cpp
// FUNCTION: 0x00839AE0
void Physics::PhysicsObject::DisableCollisionsBetweenActors()
{
    if (!scene)
        return;
    for (unsigned i = 0; i < actors.size(); ++i)
        for (unsigned j = 0; j < i; ++j)
            actors[i]->DisableCollisionWith(*actors[j]);
}

// FUNCTION: 0x00839BD0
void Physics::PhysicsObject::ReleaseActor(PhysicsActor *actor)
{
    PhysicsActor *v = actor;
    actors.RemoveValue(v);
    scene->QueueObjectRelease(actor);
}

// FUNCTION: 0x00839C00
void Physics::PhysicsObject::RemoveActor(PhysicsActor *actor)
{
    PhysicsActor *value = actor;
    actors.RemoveValue(value);
}

// A node can bind to another scene before this scene drains its queue.
// Disconnect it now, but keep the simulation's output alive until release.
static void QueueOwnedCloth(Physics::PhysicsScene *scene, Physics::PhysicsCloth *cloth)
{
    Multithreading::ScopedLock lock(&scene->mutex, true);
    if (cloth->simulatableNode)
    {
        cloth->simulatableNode->ClearPhysicsActor();
        cloth->simulatableNode = nullptr;
    }
    cloth->physicsObject = nullptr;
    scene->QueueClothRelease(cloth);
}

// FUNCTION: 0x00839C20
void Physics::PhysicsObject::ReleaseCloth(PhysicsCloth *cloth)
{
    unsigned count = cloths.size();
    cloths.RemoveValue(cloth);
    if (cloth && cloths.size() != count)
        QueueOwnedCloth(scene, cloth);
}

// FUNCTION: 0x00839C50
Physics::PhysicsObject::~PhysicsObject()
{
    while (actors.size())
        scene->QueueObjectRelease(actors.front());
    for (PhysicsCloth **it = cloths.Begin(); it != cloths.End(); ++it)
        QueueOwnedCloth(scene, *it);
    cloths.Clear(false);
}

// FUNCTION: 0x00839DA0
Physics::PhysicsActor *Physics::PhysicsObject::CreateActor(Physics::RigidBodyPrototype *desc,
                                                           const ECBase::ECString &name, bool flag)
{
    if (!desc || !scene)
        return nullptr;
    bool skip = false;
    if (desc->bodyType == 2 && scene->GetPromoteStaticToKinematic())
    {
        unsigned int n = desc->shapes.size();
        unsigned int i = 0;
        if (n > 0)
        {
            do
            {
                ShapePrototype **p = &desc->shapes[i];
                if ((*p)->kind == 6)
                {
                    skip = true;
                    break;
                }
                i = i + 1;
            } while (i < n);
        }
        if (!skip)
            desc->bodyType = 1;
    }

    PhysicsActor *const actor = new PhysicsActor(this, scene);

    int type;
    if (flag)
    {
        type = 5;
    }
    else
    {
        type = desc->collisionGroup;
        if (owner != 0)
        {
            if (g_clientExoApp != 0)
            {
                unsigned int id = owner->GetActorObjectId();
                if (g_clientExoApp->GetCreatureById(id) != 0)
                    type = 3;
                else if (g_clientExoApp->GetPlaceableById(id) != 0)
                    type = 8;
            }
        }
    }

    ISimulatableNode *ppu;
    if (owner != 0)
        ppu = owner->FindSimulatableNodeByName(&name);
    else
        ppu = 0;

    if (!actor->Create(desc, ppu, type, 0))
    {
        // The render node does not own this actor until the call succeeds.
        actor->SetSimulatableNode(nullptr);
        delete actor;
        return nullptr;
    }
    actors.push_back(actor);
    return actor;
}

// FUNCTION: 0x00839F10
Physics::PhysicsCloth *Physics::PhysicsObject::CreateCloth(GraphicsStructures::ClothDescription *desc,
                                                           const ECBase::ECString *nodeName,
                                                           Physics::MeshFootprint *meshData)
{
    ISimulatableNode *node = owner && nodeName ? owner->FindSimulatableNodeByName(nodeName) : nullptr;
    // The output transfers on entry. Only a successfully created cloth may
    // notify the node of its eventual removal or appear in AttachCloths.
    PhysicsCloth *c = new PhysicsCloth(desc, meshData, this, node);
    if (!desc || !scene || !node || !meshData || !meshData->verticesPosBegin || !meshData->indicesBegin ||
        !meshData->numVerticesPtr || !meshData->numIndicesPtr || meshData->maxVertices < 3 ||
        meshData->maxIndices < 3 || meshData->verticesPosByteStride < 3 * sizeof(float) ||
        meshData->indicesByteStride < sizeof(unsigned) ||
        (meshData->verticesNormalBegin && meshData->verticesNormalByteStride < 3 * sizeof(float)) ||
        (meshData->parentIndicesBegin && meshData->parentIndicesByteStride < sizeof(unsigned)) ||
        !c->Create(desc->collisionGroup))
    {
        c->simulatableNode = nullptr;
        delete c;
        return nullptr;
    }
    cloths.push_back(c);
    return c;
}

// FUNCTION: 0x00839FC0
unsigned int Physics::PhysicsObject::GetActorNames(ECBase::ECDynArray<ECBase::ECString> *names)
{
    for (PhysicsActor **it = actors.Begin(); it != actors.End(); ++it)
        names->push_back(*(*it)->GetName());
    return names->size();
}

// Folded with Stub::SetDword_0x28 (0x0054F750).
void Physics::PhysicsObject::SetOwner(ISimulatable *o)
{
    owner = o;
}

// Folded with G2DA::GetColumnCount (0x004ECF70).
int Physics::PhysicsObject::GetBuildState()
{
    return buildState;
}

// Folded with Stub::SetDword_0x2c (0x005552B0).
void Physics::PhysicsObject::SetBuildState(int value)
{
    buildState = value;
}
