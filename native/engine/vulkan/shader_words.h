#pragma once
#include <d3d9.h>

// SM3 instruction and operand encodings for the built-in screen transform
// and the small test shaders. Length excludes the instruction itself.
namespace dao::gfx::game::sm3 {
constexpr DWORD operand = 1u << 31;
constexpr DWORD op(DWORD opcode, DWORD words) { return opcode | (words << D3DSI_INSTLENGTH_SHIFT); }
constexpr DWORD reg(DWORD type, DWORD index)
{
    return operand | ((type & 7) << D3DSP_REGTYPE_SHIFT) | ((type & 24) << D3DSP_REGTYPE_SHIFT2) | index;
}
constexpr DWORD dst(DWORD type, DWORD index, DWORD mask = D3DSP_WRITEMASK_ALL) { return reg(type, index) | mask; }
constexpr DWORD src(DWORD type, DWORD index, DWORD swizzle = D3DSP_NOSWIZZLE) { return reg(type, index) | swizzle; }
constexpr DWORD dcl = op(D3DSIO_DCL, 2), mov = op(D3DSIO_MOV, 2);
} // namespace dao::gfx::game::sm3
