#include "programs.h"

#include "shaders/colored_none_f_gxp.h"
#include "shaders/colored_v_gxp.h"
#include "shaders/textured_alpha_none_f_gxp.h"
#include "shaders/textured_none_f_gxp.h"
#include "shaders/textured_v_gxp.h"

#include <cstdlib>

namespace dao::vita::gxm {
namespace {
const SceGxmProgramParameter *parameter(const SceGxmProgram *program, const char *name)
{
    const auto *p = sceGxmProgramFindParameterByName(program, name);
    if (!p) throw std::runtime_error("Missing GXM shader parameter");
    return p;
}

std::uint16_t input(const SceGxmProgram *program, const char *name)
{
    return static_cast<std::uint16_t>(sceGxmProgramParameterGetResourceIndex(parameter(program, name)));
}

void setMatrix(SceGxmContext *context, const SceGxmProgramParameter *uniform, const gfx::Matrix &m)
{
    void *buffer = nullptr;
    check(sceGxmReserveVertexDefaultUniformBuffer(context, &buffer), "GXM vertex uniforms");
    check(sceGxmSetUniformDataF(buffer, uniform, 0, 16, m.data()), "GXM matrix");
}

void *allocate(void *, SceSize bytes) { return std::malloc(bytes); }
void release(void *, void *ptr) { std::free(ptr); }
} // namespace

void Programs::init()
{
    constexpr unsigned pool = 64 * 1024;
    work.allocate("DAO shader memory", pool);
    vertexCode.allocate("DAO vertex", pool, Block::Kind::vertexUsse);
    fragmentCode.allocate("DAO fragment", pool, Block::Kind::fragmentUsse);
    SceGxmShaderPatcherParams params{};
    params.hostAllocCallback = allocate;
    params.hostFreeCallback = release;
    params.bufferMem = work.data();
    params.bufferMemSize = work.size();
    params.vertexUsseMem = vertexCode.data();
    params.vertexUsseMemSize = vertexCode.size();
    params.vertexUsseOffset = vertexCode.usse();
    params.fragmentUsseMem = fragmentCode.data();
    params.fragmentUsseMemSize = fragmentCode.size();
    params.fragmentUsseOffset = fragmentCode.usse();
    check(sceGxmShaderPatcherCreate(&params, &patcher), "GXM patcher");
    auto load = [&](Source id, const unsigned char *bytes) {
        const auto *source = reinterpret_cast<const SceGxmProgram *>(bytes);
        check(sceGxmProgramCheck(source), "GXM shader check");
        check(sceGxmShaderPatcherRegisterProgram(patcher, source, &ids[id]), "GXM register shader");
        return source;
    };
    const auto *tex = load(textured, textured_v_gxp);
    load(sampled, textured_none_f_gxp);
    load(masked, textured_alpha_none_f_gxp);
    const auto *color = load(colored, colored_v_gxp);
    load(solid, colored_none_f_gxp);
    textureMatrix = parameter(tex, "mvp_matrix");
    colorMatrix = parameter(color, "mvp_matrix");
    setupVertices(color, tex);
    setupFragments(color, tex);
}

void Programs::setupVertices(const SceGxmProgram *color, const SceGxmProgram *tex)
{
    const SceGxmVertexAttribute geometry[] = {
        {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, input(tex, "in_pos")},
        {1, 0, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, input(tex, "in_col")},
        // The patcher expands the two adjacent IEEE half values to float2.
        {0, offsetof(TexturedVertex, u), SCE_GXM_ATTRIBUTE_FORMAT_F16, 2, input(tex, "in_tex")}
    };
    for (unsigned i = 0; i < 2; ++i) {
        const std::uint16_t mode = i ? SCE_GXM_INDEX_SOURCE_INDEX_32BIT : SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
        const SceGxmVertexStream streams[] = {{sizeof(TexturedVertex), mode}, {sizeof(std::uint32_t), mode}};
        check(sceGxmShaderPatcherCreateVertexProgram(patcher, ids[textured], geometry, 3,
              streams, 2, &meshVertex[i]), "GXM textured vertices");
    }
    const SceGxmVertexAttribute flat[] = {
        {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, input(color, "in_pos")},
        {0, offsetof(Flat, color), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, input(color, "in_col")}
    };
    const SceGxmVertexStream ui{sizeof(Flat), SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    check(sceGxmShaderPatcherCreateVertexProgram(patcher, ids[colored], flat, 2, &ui, 1, &uiVertex),
          "GXM HUD vertices");
}

void Programs::setupFragments(const SceGxmProgram *color, const SceGxmProgram *tex)
{
    SceGxmBlendInfo alpha{};
    alpha.colorMask = SCE_GXM_COLOR_MASK_ALL;
    alpha.colorFunc = SCE_GXM_BLEND_FUNC_ADD;
    alpha.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    alpha.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    alpha.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    alpha.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
    alpha.alphaDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;

    auto create = [&](Source id, const SceGxmProgram *vertex, const SceGxmBlendInfo *blend,
                      SceGxmFragmentProgram **out) {
        check(sceGxmShaderPatcherCreateFragmentProgram(patcher, ids[id], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, blend, vertex, out), "GXM fragment program");
    };
    create(sampled, tex, nullptr, &meshFragment[0]);
    create(sampled, tex, &alpha, &meshFragment[1]);
    create(masked, tex, nullptr, &cutoutFragment);
    create(solid, color, nullptr, &uiFragment[0]);
    create(solid, color, &alpha, &uiFragment[1]);
}

Programs::~Programs()
{
    if (!patcher) return;
    for (auto *p : {meshFragment[0], meshFragment[1], cutoutFragment, uiFragment[0], uiFragment[1]})
        if (p) sceGxmShaderPatcherReleaseFragmentProgram(patcher, p);
    for (auto *p : {meshVertex[0], meshVertex[1], uiVertex})
        if (p) sceGxmShaderPatcherReleaseVertexProgram(patcher, p);
    for (auto id : ids)
        if (id) sceGxmShaderPatcherUnregisterProgram(patcher, id);
    sceGxmShaderPatcherDestroy(patcher);
}

void Programs::texture(SceGxmContext *context, bool cut, bool blend, bool wide) const
{
    sceGxmSetVertexProgram(context, meshVertex[wide]);
    sceGxmSetFragmentProgram(context, cut ? cutoutFragment : meshFragment[blend]);
}

void Programs::transform(SceGxmContext *context, const gfx::Matrix &m) const
{
    setMatrix(context, textureMatrix, m);
}

void Programs::flat(SceGxmContext *context, const gfx::Matrix &m, bool blend) const
{
    sceGxmSetVertexProgram(context, uiVertex);
    sceGxmSetFragmentProgram(context, uiFragment[blend]);
    setMatrix(context, colorMatrix, m);
}
} // namespace dao::vita::gxm
