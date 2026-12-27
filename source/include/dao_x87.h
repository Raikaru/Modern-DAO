// x87 sequences the game's own source wrote in inline assembly, which plain C++
// cannot produce with VC2005. Use these helpers (never your own __asm): they
// compile to exactly the original instructions.
//
// DAO_SinCos: the original's `fld angle; fsincos; mov ebx, <cos ptr>; fstp
// [ebx]; mov ebx, <sin ptr>; fstp [ebx]` (it also makes the function save ebx).
// Seen in Math::Matrix4x4f::RotateX 0x00A56900.
#ifndef DAO_X87_H
#define DAO_X87_H

#if defined(_M_X64)
#include <cmath>
#include <emmintrin.h>
#endif

inline void DAO_SinCos(float angle, float *sinOut, float *cosOut)
{
#if defined(_M_X64)
    // Compute both values before storing, including when the outputs alias.
    const double radians = static_cast<double>(angle);
    const float sine = static_cast<float>(std::sin(radians));
    const float cosine = static_cast<float>(std::cos(radians));
    *cosOut = cosine;
    *sinOut = sine;
#else
    __asm {
        fld angle
        fsincos
        mov ebx, cosOut
        fstp dword ptr [ebx]
        mov ebx, sinOut
        fstp dword ptr [ebx]
    }
#endif
}

// DAO_FloatToInt: the original's truncating float-to-int through SSE from a
// stack copy of the float
// (`fld [src]; fstp [esp+n]; cvttss2si eax, [esp+n]`): an inline-asm helper
// taking the float by value, as plain C++ gives _ftol2 and the intrinsic gives
// movss. Seen in D3DGraphicsDriver::PackColor 0x008699F0 and
// GraphicsStructures::CreatePrimitiveMesh 0x00558A20.
inline int DAO_FloatToInt(float f)
{
#if defined(_M_X64)
    // Preserve CVTTSS2SI truncation, including its invalid-input result.
    return _mm_cvttss_si32(_mm_set_ss(f));
#else
    __asm cvttss2si eax, f
#endif
}

#endif
