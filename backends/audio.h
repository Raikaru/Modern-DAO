#pragma once
#include "media.h"
#include <fmod_event.hpp>

namespace audio
{
using namespace wire;
using namespace FMOD;
enum Special : Word {
    CreateSystem = 0x400, MemoryInit, MemoryStats,
    FileOpen, FileClose, FileRead, FileSeek, SelectSound
};
#include "audio_ids.inl"

constexpr Word MaxBanks = 4096;
constexpr Word ReadChunk = 1024 * 1024;
static_assert(sizeof(FMOD_EVENT_WAVEBANKINFO) == 288);
static_assert(sizeof(FMOD_GUID) == 16 && sizeof(FMOD_VECTOR) == 12);
static_assert(sizeof(FMOD_RESULT) == 4 && sizeof(FMOD_CAPS) == 4);

inline FMOD_RESULT Result(Data &p) { return p.Get<FMOD_RESULT>(); }
inline void WriteString(Data &p, const char *value)
{
    p.Flag(value != nullptr);
    if (value) p.Text(value);
}
struct String
{
    bool present;
    std::string value;
    explicit String(Data &in) : present(in.Flag()), value(present ? in.Text() : "") {}
    const char *Ptr() const { return present ? value.c_str() : nullptr; }
};

template<class T> void WriteValue(Data &p, const T *value)
{
    p.Flag(value != nullptr);
    if (value) p.Store(*value);
}
template<class T> struct Optional
{
    bool present;
    T value{};
    explicit Optional(Data &in) : present(in.Flag()) { if (present) value = in.Get<T>(); }
    T *Ptr() { return present ? &value : nullptr; }
};

// Explicit wire layouts. The native records have different padding and
// pointer widths. Never transport the pointer-bearing records verbatim.
inline void EncodeAdvanced(Data &p, const FMOD_ADVANCEDSETTINGS &a)
{
    p.I(a.maxMPEGcodecs); p.I(a.maxADPCMcodecs);
    p.I(a.maxXMAcodecs); p.I(a.maxPCMcodecs); p.I(a.max3DReverbDSPs);
    p.F(a.HRTFMinAngle); p.F(a.HRTFMaxAngle); p.F(a.HRTFFreq); p.F(a.vol0virtualvol);
    p.I(a.eventqueuesize); p.U(a.defaultDecodeBufferSize); p.U(a.profileport);
}
inline FMOD_ADVANCEDSETTINGS DecodeAdvanced(Data &p)
{
    FMOD_ADVANCEDSETTINGS a{};
    a.cbsize = sizeof(a);
    a.maxMPEGcodecs = p.I(); a.maxADPCMcodecs = p.I();
    a.maxXMAcodecs = p.I(); a.maxPCMcodecs = p.I(); a.max3DReverbDSPs = p.I();
    a.HRTFMinAngle = p.F(); a.HRTFMaxAngle = p.F(); a.HRTFFreq = p.F(); a.vol0virtualvol = p.F();
    a.eventqueuesize = p.I(); a.defaultDecodeBufferSize = p.U();
    a.profileport = static_cast<unsigned short>(p.Size(65535));
    return a;
}

constexpr size_t ReverbFields = offsetof(FMOD_REVERB_CHANNELPROPERTIES, Flags) + sizeof(unsigned);
static_assert(ReverbFields <= offsetof(FMOD_REVERB_CHANNELPROPERTIES, ConnectionPoint));
template<class Info> void SendBanks(Data &p, const Info &info, size_t capacity)
{
    p.I(info.maxwavebanks);
    auto count = (std::min)(Count(info.maxwavebanks, MaxBanks), Count(capacity, MaxBanks));
    p.Put(info.wavebankinfo, count * sizeof(FMOD_EVENT_WAVEBANKINFO));
}
template<class Info> void ReceiveBanks(Data &p, Info &info)
{
    auto capacity = info.wavebankinfo ? Count(info.maxwavebanks, MaxBanks) : 0;
    info.maxwavebanks = p.Size(MaxBanks);
    auto count = (std::min)(capacity, Word(info.maxwavebanks));
    p.Read(info.wavebankinfo, count * sizeof(FMOD_EVENT_WAVEBANKINFO));
}
inline bool TextProperty(const char *name)
{
    return name && (!_stricmp(name, "all_lines_list") || !_stricmp(name, "name"));
}
} // namespace audio
