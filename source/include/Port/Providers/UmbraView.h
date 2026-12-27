#pragma once
#include "Port/Visibility.h"
#include "Umbra/Camera.h"
#include "Umbra/Commander.h"
#include "Umbra/Matrix4x4.h"
#include "Umbra/Object.h"
#include "Umbra/OBBModel.h"

namespace dao { namespace port { namespace visibility {
inline Umbra::Matrix4x4 matrix(const Transform &pose)
{
    Umbra::Matrix4x4 result;
    result.row0 = {pose.row0.x, pose.row0.y, pose.row0.z, pose.row0.w};
    result.row1 = {pose.row1.x, pose.row1.y, pose.row1.z, pose.row1.w};
    result.row2 = {pose.row2.x, pose.row2.y, pose.row2.z, pose.row2.w};
    result.row3 = {pose.row3.x, pose.row3.y, pose.row3.z, pose.row3.w};
    return result;
}

inline Cell borrow(Umbra::Cell *cell) { return reinterpret_cast<Cell>(cell); }
inline Umbra::Cell *native(Cell cell) { return reinterpret_cast<Umbra::Cell *>(cell); }

inline Proxy adopt(Umbra::Object *object) { return reinterpret_cast<Proxy>(object); }
inline Model adopt(Umbra::OBBModel *model) { return reinterpret_cast<Model>(model); }
inline Umbra::Object *native(Proxy object) { return reinterpret_cast<Umbra::Object *>(object); }

class UmbraObjects final : public Objects
{
  public:
    void enabled(Proxy object, bool value) override { native(object)->set(Umbra::Object::Enabled, value); }
    void unbounded(Proxy object, bool value) override { native(object)->set(Umbra::Object::Unbounded, value); }
    void occluder(Proxy object, bool value) override { native(object)->set(Umbra::Object::Occluder, value); }
    void pose(Proxy object, const Transform &transform) override
    {
        native(object)->setObjectToCellMatrix(matrix(transform));
    }
    void *releaseProxy(Proxy object) override
    {
        auto *proxy = native(object);
        auto *user = proxy->getUserPointer();
        proxy->setUserPointer(nullptr);
        proxy->release();
        return user;
    }
    void releaseModel(Model model) override { reinterpret_cast<Umbra::OBBModel *>(model)->release(); }
};

inline Objects &selectedObjects()
{
    static UmbraObjects backend;
    return backend;
}

class UmbraView final : public View
{
    Umbra::Camera &camera;
    Umbra::Commander &commands;

  public:
    UmbraView(Umbra::Camera &cam, Umbra::Commander &sink) : camera(cam), commands(sink) {}
    void pose(const Transform &transform) override
    {
        camera.setCameraToCellMatrix(matrix(transform));
    }
    void projection(const Frustum &f) override
    {
        Umbra::Frustum native;
        native.ortho = f.orthographic ? 1 : 0;
        native.left = f.left;
        native.right = f.right;
        native.top = f.top;
        native.bottom = f.bottom;
        native.nearPlane = f.nearPlane;
        native.farPlane = f.farPlane;
        camera.setFrustum(native);
    }
    void viewport(int width, int height, bool cull) override
    {
        camera.setParameters(width, height, cull ? 3u : 0u, 1.0f, 1.0f);
    }
    void resolve() override { camera.resolveVisibility(&commands, 1, 0.0f); }
};

inline UmbraView bind(Umbra::Camera &camera, Umbra::Commander &commands)
{
    return UmbraView(camera, commands);
}
}}} // namespace dao::port::visibility
