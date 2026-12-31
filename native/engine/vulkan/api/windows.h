#pragma once
#ifdef _WIN32
#include_next <windows.h>
#else
// Fixed width types used by the portable engine and the public D3D9 declarations.
// The game and the renderer use the host C++ calling convention throughout.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cfloat>
#include <cwchar>

using BYTE = std::uint8_t;
using WORD = std::uint16_t;
using DWORD = std::uint32_t;
using LONG = std::int32_t;
using ULONG = std::uint32_t;
using UINT = unsigned;
using UINT8 = std::uint8_t;
using UINT16 = std::uint16_t;
using UINT32 = std::uint32_t;
using UINT64 = std::uint64_t;
using INT = int;
using INT64 = std::int64_t;
using LONGLONG = std::int64_t;
using ULONGLONG = std::uint64_t;
using LONG_PTR = std::intptr_t;
using ULONG_PTR = std::uintptr_t;
using DWORD_PTR = std::uintptr_t;
using UINT_PTR = std::uintptr_t;
using SIZE_T = std::size_t;
using BOOL = int;
using WINBOOL = BOOL;
inline void ZeroMemory(void *dst, SIZE_T bytes) { std::memset(dst, 0, bytes); }
using HRESULT = std::int32_t;
using CHAR = char;
using UCHAR = unsigned char;
using WCHAR = wchar_t;
using FLOAT = float;
using DOUBLE = double;
using VOID = void;
using PVOID = void *;
using LPVOID = void *;
using LPCVOID = const void *;
using LPSTR = char *;
using LPCSTR = const char *;
using LPWSTR = wchar_t *;
using LPCWSTR = const wchar_t *;
using LPBYTE = BYTE *;
using LPDWORD = DWORD *;
using LPBOOL = BOOL *;
using LPUINT = UINT *;
using HANDLE = void *;
using HINSTANCE = HANDLE;
using HMODULE = HANDLE;
using HWND = HANDLE;
using HMONITOR = HANDLE;
using HDC = HANDLE;
using COLORREF = DWORD;
struct RECT { LONG left, top, right, bottom; };
struct POINT { LONG x, y; };
using LPRECT = RECT *;
using LPCRECT = const RECT *;
struct RGNDATA;
struct PALETTEENTRY { BYTE peRed, peGreen, peBlue, peFlags; };
struct LUID { DWORD LowPart; LONG HighPart; };
union LARGE_INTEGER {
    struct { DWORD LowPart; LONG HighPart; };
    LONGLONG QuadPart;
};
struct GUID {
    std::uint32_t Data1;
    std::uint16_t Data2, Data3;
    std::uint8_t Data4[8];
};
using IID = GUID;
using REFIID = const GUID &;
using REFGUID = const GUID &;
using LPGUID = GUID *;
inline bool operator==(REFGUID a, REFGUID b) { return !std::memcmp(&a, &b, sizeof(a)); }
inline bool operator!=(REFGUID a, REFGUID b) { return !(a == b); }
#define WINAPI
#define TRUE 1
#define FALSE 0
#define __MSABI_LONG(v) (v)
#define DUMMYSTRUCTNAME
#define DUMMYUNIONNAME
#define MAKE_HRESULT(s,f,c) static_cast<HRESULT>((DWORD(s) << 31) | (DWORD(f) << 16) | DWORD(c))
#define SUCCEEDED(hr) (static_cast<HRESULT>(hr) >= 0)
#define FAILED(hr) (static_cast<HRESULT>(hr) < 0)
constexpr HRESULT S_OK = 0, S_FALSE = 1;
constexpr HRESULT E_NOTIMPL = HRESULT(0x80004001u), E_NOINTERFACE = HRESULT(0x80004002u);
constexpr HRESULT E_POINTER = HRESULT(0x80004003u), E_ABORT = HRESULT(0x80004004u);
constexpr HRESULT E_FAIL = HRESULT(0x80004005u), E_INVALIDARG = HRESULT(0x80070057u);
constexpr HRESULT E_OUTOFMEMORY = HRESULT(0x8007000eu);
#define WINELIB_NAME_AW(n) n##W
#define DECL_WINELIB_TYPE_AW(n) using n = n##W;
#define DEFINE_GUID(n,a,b,c,...) inline constexpr GUID n{a,b,c,{__VA_ARGS__}};
#define __CRT_UUID_DECL(...)
#include "objbase.h"
#endif
