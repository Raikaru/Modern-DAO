#pragma once

#include "contacts.h"
#include "device.h"
#include "layout.h"

namespace dao::vita::gxm {
class Programs {
public:
    void init();
    ~Programs();

    // These set up the vertex and fragment programs and their uniforms.
    // The caller binds the actual vertex streams, textures and indices.
    void texture(SceGxmContext *, bool cut, bool blend, bool wide) const;
    void transform(SceGxmContext *, const gfx::Matrix &) const;
    void flat(SceGxmContext *, const gfx::Matrix &, bool blend) const;
    unsigned memory() const { return work.size() + vertexCode.size() + fragmentCode.size(); }

private:
    Block work, vertexCode, fragmentCode;
    SceGxmShaderPatcher *patcher = nullptr;
    enum Source { textured, sampled, masked, colored, solid, count };
    SceGxmShaderPatcherId ids[count] = {};
    const SceGxmProgramParameter *textureMatrix = nullptr, *colorMatrix = nullptr;
    SceGxmVertexProgram *meshVertex[2] = {}, *uiVertex = nullptr;
    SceGxmFragmentProgram *meshFragment[2] = {}, *cutoutFragment = nullptr, *uiFragment[2] = {};

    void setupVertices(const SceGxmProgram *color, const SceGxmProgram *texture);
    void setupFragments(const SceGxmProgram *color, const SceGxmProgram *texture);
};
} // namespace dao::vita::gxm
