// Use the actual game material pass and allocator, without a window or GPU.
#include "PCH/GraphicsPCH.h"
#include "D3DDriver/ShaderParameter.h"
#include "Graphics/MaterialParam.h"
#include "Graphics/MaterialPass.h"
#include "Graphics.h"
#include "Renderer/RenderContext.h"
#include <cstdio>
#include <cstring>

namespace
{
class Scalar final : public Graphics::MaterialParam
{
public:
    Scalar() : MaterialParam(0) {}
    int GetType() override { return 1; }
    bool Apply(Graphics::VertexShader *, Graphics::PixelShader *, Graphics::MaterialParameterBlock *,
               Graphics::GraphicsDriver *) override { return true; }
    void SetValue(const void *, unsigned, Graphics::MaterialParameterBlock *) override {}
};

class Matrix final : public Graphics::MaterialParam
{
public:
    Matrix() : MaterialParam(0) {}
    int GetType() override { return 5; }
    bool Apply(Graphics::VertexShader *, Graphics::PixelShader *, Graphics::MaterialParameterBlock *,
               Graphics::GraphicsDriver *) override { return true; }
    void SetValue(const void *src, unsigned n, Graphics::MaterialParameterBlock *) override
    {
        if (n == sizeof(value))
            value = *static_cast<const Math::Matrix4x4f *>(src);
    }
    Math::Matrix4x4f value;
};

bool cameraProducts()
{
    using Math::Matrix4x4f;
    Renderer::RenderContext ctx;
    Matrix result;
    const auto check = [&](unsigned usage, const Matrix4x4f &expected) {
        return Graphics::ProvideMatrixParameter(usage, &ctx, &result, nullptr) &&
               !std::memcmp(result.value.m, expected.m, sizeof(expected.m));
    };
    unsigned seed = 37;
    auto randomize = [&](Matrix4x4f &m) {
        for (float &v : m.m)
        {
            seed = seed * 1664525u + 1013904223u;
            v = float(int(seed >> 10) - 2097152) / 1048576.f;
        }
    };
    for (unsigned i = 0; i < 257; ++i)
    {
        // Check the default camera first, then change just the projection,
        // just the view, or both. Each camera draws several different parts.
        if (i)
        {
            Matrix4x4f view = ctx.viewMatrix;
            if (i % 3 != 1)
                randomize(view);
            if (i % 3 != 2)
                randomize(ctx.projection);
            ctx.SetViewMatrix(view);
        }
        Matrix4x4f product, inverse, transpose;
        Matrix4x4f::Multiply(&product, &ctx.projection, &ctx.viewMatrix);
        ctx.viewMatrix.InverseRigid(&inverse);
        if (!check(0x27, product) || !check(0x25, inverse) || !check(0x26, *inverse.Transpose(&transpose)))
            return false;
        for (unsigned j = 0; j < 7; ++j)
        {
            randomize(ctx.partMatrix);
            Matrix4x4f combined;
            Matrix4x4f::Multiply(&combined, &product, &ctx.partMatrix);
            if (!check(7, combined) || !check(8, *combined.Transpose(&transpose)))
                return false;
        }
    }
    return true;
}
}

namespace dao::bench
{
int materialRangeCheck()
{
    Graphics::MaterialPass pass;
    D3DDriver::ShaderParameter handle;
    Scalar first, last;
    first.vertexShaderHandle = last.vertexShaderHandle = last.pixelShaderHandle = &handle;
    first.vertexRegister = 2;
    first.vertexBlockOffset = 0;
    first.vertexRegisterCount = 2;
    last.vertexRegister = 10;
    last.vertexBlockOffset = 2;
    last.vertexRegisterCount = 1;
    last.pixelRegister = 1;
    last.pixelBlockOffset = 3;
    last.pixelRegisterCount = 1;
    ECBase::ECDynArray<Graphics::MaterialParam *> params(0);
    params.push_back(&first);
    params.push_back(&last);
    auto &ranges = pass.uploadLayout.ranges;
    auto is = [&](unsigned i, bool vertex, unsigned slot, unsigned start, unsigned count) {
        const auto &r = ranges[i];
        return r.vertexStage == vertex && r.floatFlag && r.slotOffset == slot &&
               r.startRegister == start && r.count == count;
    };

    // A discontinuity on the final parameter must preserve its slot.
    pass.BuildConstantRanges(&params, true);
    pass.BuildConstantRanges(&params, false);
    if (ranges.InlineSize() != 3 || !is(0, true, 0, 2, 2) ||
        !is(1, true, 2, 10, 1) || !is(2, false, 3, 1, 1))
        return 1;

    // Re-resolve the vertex stage with contiguous registers. The pixel
    // stage remains unchanged, and no stale vertex descriptor survives.
    last.vertexRegister = 4;
    pass.BuildConstantRanges(&params, true);
    if (ranges.InlineSize() != 2 || !is(0, true, 0, 2, 3) || !is(1, false, 3, 1, 1))
        return 2;
    params.Clear(false);
    pass.BuildConstantRanges(&params, false);
    if (ranges.InlineSize() != 1 || !is(0, true, 0, 2, 3))
        return 3;
    pass.BuildConstantRanges(&params, true);
    if (ranges.InlineSize() != 0)
        return 4;
    if (!cameraProducts())
        return 5;
    std::puts("Material register splits, reloads and camera products passed");
    return 0;
}
}
