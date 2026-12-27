#pragma once
#include "wire.h"
#ifdef DAO_BINK_EXPORTS
#include "bink_export.h"
#else
#include "BINK.h"
#endif

namespace video
{
using namespace wire;
enum Action : Word {
    Sound = 0x100, Open, Close, Info, Volume, Summary, Key, Seek,
    Pause, Wait, Decode, ShouldSkip, Next, Last
};

// The supplied 1.8.21 x86 decoder can overflow a 32-bit quotient when
// calculating TotalReadSpeed after a cached seek. It has already filled the
// playback counters used for the game's D3D device-reset path. Keep only
// measurements the decoder wrote. Other faults must continue to propagate.
#ifndef _WIN64
inline void ReadSummary(BINK *movie, BINKSUMMARY &summary)
{
    summary = {};
    __try {
        BinkGetSummary(movie, &summary);
    } __except (GetExceptionCode() == EXCEPTION_INT_DIVIDE_BY_ZERO &&
                summary.TotalFrames == movie->frames
                    ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        // This decoder fills the dimensions after computing the data rate.
        summary.Width = movie->width;
        summary.Height = movie->height;
        OutputDebugStringA("Bink read-rate overflow, using decoder playback counters");
    }
}
#endif

inline BINKPLANE &Plane(BINKFRAMEPLANESET &s, int i)
{
    switch (i) {
    case 0: return s.YPlane;
    case 1: return s.cRPlane;
    case 2: return s.cBPlane;
    default: return s.APlane;
    }
}
inline bool Full(int i) { return i == 0 || i == 3; }
inline Word Width(const BINKFRAMEBUFFERS &s, int i)
{
    return Full(i) ? s.YABufferWidth : s.cRcBBufferWidth;
}
inline Word Height(const BINKFRAMEBUFFERS &s, int i)
{
    return Full(i) ? s.YABufferHeight : s.cRcBBufferHeight;
}
inline void Validate(const BINKFRAMEBUFFERS &s)
{
    Check(s.TotalFrames >= 1 && s.TotalFrames <= BINKMAXFRAMEBUFFERS &&
          s.FrameNum < unsigned(s.TotalFrames), "Unexpected Bink frame count");
    for (int i : {0,1}) {
        auto w = Width(s,i), h = Height(s,i);
        Check(w && h && w <= 8192 && h <= 8192, "Unexpected Bink dimensions");
    }
}

struct Surfaces
{
    BINKFRAMEBUFFERS info{};
    Bytes stores[BINKMAXFRAMEBUFFERS][4];

    void Allocate(Word extraPitch = 0)
    {
        Validate(info);
        size_t total = 0;
        for (int n = 0; n < info.TotalFrames; ++n) {
            for (int i = 0; i < 4; ++i) {
                auto &plane = Plane(info.Frames[n], i);
                if (!plane.Allocate) continue;
                plane.BufferPitch = ((Width(info,i) + 63u) & ~63u) + extraPitch;
                const size_t bytes = size_t(plane.BufferPitch) * Height(info,i);
                Check(bytes + total <= 2u * Limit, "Video buffer limit exceeded");
                total += bytes;
                auto &storage = stores[n][i];
                storage.resize(bytes + 63);
                size_t shift = (0u - reinterpret_cast<UINT_PTR>(storage.data())) & 63;
                plane.Buffer = storage.data() + shift;
            }
        }
    }
};
} // namespace video

namespace video
{
// Row strides belong to the renderer and the Win32 decoder independently.
// The shared area contains the active slot packed without row padding.
inline Word Transfer(BINKFRAMEBUFFERS &s, Byte *base, Word capacity, bool upload)
{
    Validate(s);
    Word cursor = 0;
    for (int i = 0; i < 4; ++i) {
        BINKPLANE &p = Plane(s.Frames[s.FrameNum], i);
        if (!p.Allocate) continue;
        Word w = Width(s, i), h = Height(s, i);
        Check(p.Buffer && p.BufferPitch >= w && h <= (capacity - cursor) / w,
              "Missing or short Bink plane");
        auto *line = static_cast<Byte *>(p.Buffer);
        for (Word y = 0; y < h; ++y) {
            if (upload) std::memcpy(line, base + cursor, w);
            else std::memcpy(base + cursor, line, w);
            line += p.BufferPitch;
            cursor += w;
        }
    }
    return cursor;
}
} // namespace video
