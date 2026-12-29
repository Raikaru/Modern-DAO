// Use the actual game material pass and allocator, without a window or GPU.
#include "PCH/GraphicsPCH.h"
#include "D3DDriver/ShaderParameter.h"
#include "Graphics/MaterialParam.h"
#include "Graphics/MaterialPass.h"
#include <cstdio>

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
    std::puts("Material register splits and reloads passed");
    return 0;
}
}
