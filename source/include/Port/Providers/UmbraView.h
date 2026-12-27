#pragma once
#include "Port/Visibility.h"
#include "Umbra/Camera.h"
#include "Umbra/Commander.h"
#include "Umbra/Matrix4x4.h"

namespace dao { namespace port { namespace visibility {
class UmbraView final : public View
{
    Umbra::Camera &camera;
    Umbra::Commander &commands;

    template <class Destination>
    static void copyRow(Destination &to, const Row &from)
    {
        to.x = from.x;
        to.y = from.y;
        to.z = from.z;
        to.w = from.w;
    }

  public:
    UmbraView(Umbra::Camera &cam, Umbra::Commander &sink) : camera(cam), commands(sink) {}
    void pose(const Transform &matrix) override
    {
        Umbra::Matrix4x4 native;
        copyRow(native.row0, matrix.row0);
        copyRow(native.row1, matrix.row1);
        copyRow(native.row2, matrix.row2);
        copyRow(native.row3, matrix.row3);
        camera.setCameraToCellMatrix(native);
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
