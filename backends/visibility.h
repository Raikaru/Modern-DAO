#pragma once
#include "wire.h"
#include "Umbra/Camera.h"
#include "Umbra/Cell.h"
#include "Umbra/Commander.h"
#include "Umbra/Frustum.h"
#include "Umbra/Library.h"
#include "Umbra/Matrix4x4.h"
#include "Umbra/OBBModel.h"
#include "Umbra/SphereModel.h"
#include "Umbra/Vector.h"
#include "Renderer/EclipseUmbraServices.h"
// The reconstructed Object declaration lives inside a large rendering header.
// Use its exact definition without importing the entire renderer into Win32.
#include "object.inl"

namespace visibility
{
using namespace wire;
using namespace Umbra;
static_assert(sizeof(Matrix4x4) == 64 && sizeof(Frustum) == 28);
static_assert(sizeof(Vector3) == 12 && sizeof(Vector4) == 16);
constexpr Word MaxTriangleCount = 65536;

enum Action : Word {
    Init = 0x200, Shutdown, Defaults, CreateCamera, CreateCell, CreateBox, CreateSphere, CreateObject,
    Release, TestProperty, Commands, Resolve,
    // Worker -> game callbacks on the rendering thread.
    Emit = 0x300, CreateQuery, DestroyQuery, ServiceError
};
enum Change : Word {
    CellMatrix, CameraMatrix, ObjectMatrix, ObjectCell, CameraCell, Property, Parameters,
    Mask, Lens, User
};
} // namespace visibility
