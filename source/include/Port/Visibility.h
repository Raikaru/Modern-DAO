#pragma once
#include <memory>

namespace dao { namespace port { namespace visibility {
struct Row
{
    float x, y, z, w;
};
struct Transform
{
    Row row0, row1, row2, row3;
};
// The renderer uses the same row order for object and camera transforms.
// Keep the engine matrix and any D3D union out of this header.
template <class Matrix>
Transform fromRows(const Matrix &m)
{
    return {{m.row0.x, m.row0.y, m.row0.z, m.row0.w},
            {m.row1.x, m.row1.y, m.row1.z, m.row1.w},
            {m.row2.x, m.row2.y, m.row2.z, m.row2.w},
            {m.row3.x, m.row3.y, m.row3.z, m.row3.w}};
}

// A binding owns the primary proxy, its optional shadow and, for nodes
// with custom bounds, one model. Only a backend interprets these identities.
struct ProxyToken;
struct ModelToken;
using Proxy = ProxyToken *;
using Model = ModelToken *;

class Objects
{
  public:
    virtual ~Objects() = default;
    virtual void enabled(Proxy object, bool value) = 0;
    virtual void unbounded(Proxy object, bool value) = 0;
    virtual void occluder(Proxy object, bool value) = 0;
    virtual void pose(Proxy object, const Transform &transform) = 0;
    virtual void *releaseProxy(Proxy object) = 0; // Returns detached game metadata.
    virtual void releaseModel(Model model) = 0;
};

Objects &objects();

template <class Dispose>
void release(Objects &backend, Proxy &object, Proxy &shadow, Model &model, Dispose dispose)
{
    if (object)
        dispose(backend.releaseProxy(object));
    if (shadow)
        dispose(backend.releaseProxy(shadow));
    if (model)
        backend.releaseModel(model);
    object = shadow = nullptr;
    model = nullptr;
}

struct Frustum
{
    float left, right, top, bottom;
    float nearPlane, farPlane;
    bool orthographic;
};

inline Frustum perspective(float width, float height, float nearPlane, float farPlane)
{
    return {-width * 0.5f, width * 0.5f, height * 0.5f, -height * 0.5f, nearPlane, farPlane, false};
}

inline Frustum orthographic(float left, float right, float top, float bottom, float nearPlane, float farPlane)
{
    // The engine's orthographic Y axis points down in viewport coordinates.
    return {left, right, bottom, top, nearPlane, farPlane, true};
}

// Command delivery belongs to the backend, bound when the view is created.
class View
{
  public:
    virtual ~View() = default;
    virtual void pose(const Transform &cameraToCell) = 0;
    virtual void projection(const Frustum &frustum) = 0;
    virtual void viewport(int width, int height, bool cull) = 0;
    virtual void resolve() = 0;
};

// A shadow query completes before resolve returns. The camera is owned by
// one cascade, the cell is borrowed from the world, and the sink stays local.
struct CellToken;
using Cell = CellToken *;
class ShadowSink
{
  public:
    virtual ~ShadowSink() = default;
    virtual void visible(void *metadata) = 0;
};

class ShadowCamera
{
  public:
    virtual ~ShadowCamera() = default;
    virtual void resize(int size) = 0;
    virtual void attach(Cell cell) = 0;
    virtual void configure(const Transform &pose, const Frustum &projection) = 0;
    virtual void resolve(ShadowSink &sink) = 0;
};
std::unique_ptr<ShadowCamera> createShadowCamera();
}}} // namespace dao::port::visibility
