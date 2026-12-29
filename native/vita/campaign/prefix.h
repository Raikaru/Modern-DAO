#pragma once

// Compiler spellings used by the original VM declarations. No desktop PCH,
// SDK, port platform services or global game allocator are needed.
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>
#ifndef _MSC_VER
#ifndef __cdecl
#define __cdecl
#endif
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __forceinline
#define __forceinline inline
#endif
#ifndef __declspec
#define __declspec(spec)
#endif
#ifndef __int64
#define __int64 long long
#endif
#ifndef _WIN32
[[noreturn]] inline void _invalid_parameter_noinfo() { std::abort(); }
#endif
#endif
