#pragma once

namespace dao { namespace port { namespace visibility {
struct Row
{
    float x, y, z, w;
};
struct Transform
{
    Row row0, row1, row2, row3;
};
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
}}} // namespace dao::port::visibility
