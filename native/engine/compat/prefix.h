#pragma once
#include <string>
#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cmath>
#include <cassert>
#include <climits>
#include <strings.h>
#include "intrin.h"
#include "wideformat.h"
#include "Port/Providers/StandardHost.h"
#define DAO_INPUT_PROVIDER_HEADER "Port/Providers/SdlInput.h"
#define DAO_WINDOW_PROVIDER_HEADER "host_display.h"
#define DAO_APPLICATION_PROVIDER_HEADER "host_application.h"
#ifndef _WIN32
#define _stricmp strcasecmp
#define _wcsicmp wcscasecmp
#define _strnicmp strncasecmp
#define _wcsnicmp wcsncasecmp
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define _vsnwprintf dao::port::text::formatWide
#define _snwprintf dao::port::text::printWide
#define _finite std::isfinite
#define _isnan std::isnan
#endif
#define _alloca __builtin_alloca
#define _countof(array) (sizeof(array) / sizeof(array[0]))
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#undef SendMessage
#undef GetObject
#else
#define LF_FACESIZE 32
struct TEXTMETRICA;
struct TEXTMETRICW;
#define STDAPI extern "C" HRESULT
#define STDAPI_(x) extern "C" x
#endif
#include <vector>
#include <map>
#include <set>
#include <functional>
#include <list>
#include <algorithm>
#include <stdexcept>
#include <memory>
#include <utility>
#include <cstdarg>
#include <cstdio>
#define DECLARE_INTERFACE_IID_(x, y, id) DECLARE_INTERFACE_(x, y)
#define DECLARE_INTERFACE_IID(x, id) DECLARE_INTERFACE(x)
using HBITMAP = struct HBITMAP__ *;
typedef long long LONG64;
#ifndef _WIN32
#define _wcstoui64 wcstoull
#endif
#define __max(a, b) ((a) > (b) ? (a) : (b))
#define __min(a, b) ((a) < (b) ? (a) : (b))
#ifndef _WIN32
[[noreturn]] inline void _invalid_parameter_noinfo()
{
    std::abort();
}
#endif
#ifdef _WIN32
#include <float.h>
#include <stdio.h>
#include <wchar.h>
#include <time.h>
#else
#define _FPCLASS_SNAN 1
#define _FPCLASS_QNAN 2
#define _FPCLASS_NINF 4
#define _FPCLASS_PINF 0x200
inline int _fpclass(double v)
{
    return std::isnan(v) ? 2 : std::isinf(v) ? (v < 0 ? 4 : 512) : 0;
}
#endif
#ifndef _WIN32
inline int _vswprintf_c_l(wchar_t *dst, size_t n, const wchar_t *fmt, void *, va_list args)
{
    return dao::port::text::formatWide(dst, n, fmt, args);
}
inline int _vscwprintf(const wchar_t *fmt, va_list args)
{
    return dao::port::text::measureWide(fmt, args);
}
#endif
#ifndef _WIN32
#define InterlockedExchange(p, v) __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST)
#define InterlockedExchangeAdd(p, v) __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST)
#define InterlockedCompareExchange(p, x, c) __sync_val_compare_and_swap(p, c, x)
#define InterlockedExchange64 InterlockedExchange
#define InterlockedExchangeAdd64 InterlockedExchangeAdd
#define InterlockedCompareExchange64 InterlockedCompareExchange

struct GUID;
using LPGUID = GUID *;
struct IStream;
struct GLYPHMETRICSFLOAT;
using DOUBLE = double;
using HICON = struct HICON__ *;
using LRESULT = std::intptr_t;
using LPARAM = std::intptr_t;
using WPARAM = std::uintptr_t;
#define CALLBACK
struct WNDCLASSEXW
{
};

#endif
#include <ctime>
#include <charconv>
#include <chrono>
#include <mutex>
#include <thread>
#include <limits>
#include <strings.h>
#include <type_traits>
#include <cerrno>
#include <cwctype>
#define GFC_NO_BUILTIN_KOREAN_IME
#ifndef _WIN32
using __time64_t = long long;
inline __time64_t _time64(__time64_t *out)
{
    auto t = std::time(nullptr);
    if (out)
        *out = t;
    return t;
}
inline tm *_localtime64(const __time64_t *timep)
{
    thread_local tm t;
    time_t input = *timep;
    return localtime_r(&input, &t);
}
inline wchar_t *_wctime64(const __time64_t *timep)
{
    thread_local wchar_t text[64];
    auto t = _localtime64(timep);
    return t && std::wcsftime(text, 64, L"%a %b %e %H:%M:%S %Y\n", t) ? text : nullptr;
}
#endif
#ifndef _WIN32
inline int wcstombs_s(size_t *written, char *out, size_t n, const wchar_t *in, size_t limit)
{
    if (!n || !out || !in)
        return EINVAL;
    const auto length = std::wcstombs(out, in, std::min(limit, n - 1));
    if (length == size_t(-1))
    {
        *out = 0;
        return EILSEQ;
    }
    out[length] = 0;
    if (written)
        *written = length + 1;
    return 0;
}
inline int _wtoi(const wchar_t *s)
{
    return int(std::wcstol(s, nullptr, 10));
}
inline double _wtof(const wchar_t *s)
{
    return std::wcstod(s, nullptr);
}
#endif
#ifndef _WIN32
inline char *itoa(int val, char *out, int radix)
{
    if (radix < 2 || radix > 36)
        return nullptr;
    char buf[36];
    auto end =
        radix == 10 ? std::to_chars(buf, buf + 35, val, radix) : std::to_chars(buf, buf + 35, (unsigned)val, radix);
    *end.ptr = 0;
    return std::strcpy(out, buf);
}
inline wchar_t *wcstok(wchar_t *s, const wchar_t *delim)
{
    thread_local wchar_t *p{};
    return std::wcstok(s, delim, &p);
}
#endif
#ifndef _WIN32
#define vswprintf_s vswprintf
#define _vswprintf(d, f, a) std::vswprintf((d), _countof(d), (f), (a))
#define lstrlenW(x) ((int)std::wcslen(x))
#endif
#ifndef _WIN32
#define INFINITE 0xffffffffu
#define ERROR_SUCCESS 0
#define mmioFOURCC(a, b, c, d)                                                                                     \
    (std::uint32_t(a) | (std::uint32_t(b) << 8) | (std::uint32_t(c) << 16) | (std::uint32_t(d) << 24))
inline unsigned GetTickCount()
{
    return unsigned(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}
inline void Sleep(unsigned ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

#ifdef _WIN32
#include <sys/stat.h>
#else
#include <sys/stat.h>
#define __stat64 stat
#define _stat64 stat
#define _fstat64 fstat
#define _fileno fileno
#define _strtoui64 strtoull
#define swscanf_s swscanf
#define _mktime64 std::mktime
#define wsprintfW(out, fmt, ...) std::swprintf(out, _countof(out), fmt, __VA_ARGS__)
inline tm *_gmtime64(const __time64_t *ts)
{
    thread_local tm t;
    time_t input = *ts;
    return gmtime_r(&input, &t);
}
inline int strncpy_s(char *dst, size_t size, const char *src, size_t n)
{
    if (!dst || !size || !src)
        return EINVAL;
    size_t len = ::strnlen(src, std::min(n, size));
    if (len >= size)
    {
        dst[0] = 0;
        return ERANGE;
    }
    std::memcpy(dst, src, len);
    dst[len] = 0;
    return 0;
}
inline int strcpy_s(char *dst, size_t size, const char *src)
{
    return strncpy_s(dst, size, src, size);
}
inline int fopen_s(FILE **f, const char *file, const char *mode)
{
    *f = std::fopen(file, mode);
    return *f ? 0 : errno;
}
#endif
#ifndef _WIN32
inline int _vsnprintf_s(char *buf, size_t size, size_t limit, const char *fmt, va_list va)
{
    size_t cap = limit == SIZE_MAX ? size : std::min(size, limit + 1);
    int n = std::vsnprintf(buf, cap, fmt, va);
    return n >= 0 && size_t(n) < cap ? n : -1;
}
#endif
inline void OutputDebugStringA(const char *s)
{
    if (s)
        std::fputs(s, stderr);
}

#ifndef _WIN32
#define _difftime64 std::difftime
#define _mkgmtime64 timegm
#endif
using CRITICAL_SECTION = std::recursive_mutex *;
inline void InitializeCriticalSection(CRITICAL_SECTION *p)
{
    *p = new std::recursive_mutex;
}
inline void EnterCriticalSection(CRITICAL_SECTION *p)
{
    (*p)->lock();
}
inline void LeaveCriticalSection(CRITICAL_SECTION *p)
{
    (*p)->unlock();
}
inline int TryEnterCriticalSection(CRITICAL_SECTION *p)
{
    return (*p)->try_lock();
}
inline void DeleteCriticalSection(CRITICAL_SECTION *p)
{
    delete *p;
    *p = nullptr;
}
#include <windows.h>
inline bool QueryPerformanceFrequency(LARGE_INTEGER *out)
{
    out->QuadPart = 1000000000;
    return true;
}
inline bool QueryPerformanceCounter(LARGE_INTEGER *out)
{
    out->QuadPart =
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count();
    return true;
}
#ifdef _WIN32
#include <process.h>
// Declared by hand: <windows.h> here is the portable stand-in.
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentThreadId();
#else
#include <unistd.h>
inline unsigned GetCurrentThreadId()
{
    return static_cast<unsigned>(gettid());
}
#endif
#endif
