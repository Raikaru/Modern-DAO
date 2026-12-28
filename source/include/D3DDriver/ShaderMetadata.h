#pragma once
#include <d3dx9shader.h>

#if defined(DAO_LINUX_ENGINE)
// The native reader bounds every CTAB offset by the shader size from D3D9.
HRESULT readShaderMetadata(const DWORD *tokens, unsigned bytes, ID3DXConstantTable **out);
#else
inline HRESULT readShaderMetadata(const DWORD *tokens, unsigned, ID3DXConstantTable **out)
{
    return D3DXGetShaderConstantTable(tokens, out);
}
#endif
