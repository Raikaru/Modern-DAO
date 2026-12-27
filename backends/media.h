#pragma once
#include "wire.h"

namespace media
{
using namespace wire;
constexpr Word PictureBytes = 32u * 1024 * 1024;
struct Pictures
{
    Handle file;
    Byte *pixels;
#ifdef _WIN64
    Pictures()
    {
        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        file.Reset(CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, PictureBytes, nullptr));
        Check(file.Get(), "Cannot create video transfer area");
        pixels = static_cast<Byte *>(MapViewOfFile(file.Get(), FILE_MAP_READ, 0, 0, PictureBytes));
        Check(pixels, "Cannot map shared video for reading");
    }
#else
    explicit Pictures(HANDLE h)
    {
        file.Reset(h);
        pixels = static_cast<Byte *>(MapViewOfFile(file.Get(), FILE_MAP_WRITE, 0, 0, PictureBytes));
        Check(pixels, "Cannot map shared video for writing");
    }
#endif
    ~Pictures() { UnmapViewOfFile(pixels); }
};

#ifdef _WIN64
void StartCallbacks(Pair pipes);
struct Session
{
    Pictures pictures;
    Child worker{L"dao-media-x86.exe", true, pictures.file.Get()};
    Session() { StartCallbacks(worker.TakeCallbacks()); }
    Packet Request(const Packet &in) { return worker.Pipe().Call(in); }
};
inline Session &Get()
{
    static Session session;
    return session;
}
inline std::recursive_mutex &Lock()
{
    static std::recursive_mutex mutex;
    return mutex;
}
using Access = std::lock_guard<std::recursive_mutex>;
// An opaque identifier for DAO's GetOutputHandle -> SetDirectSound path.
// The actual IDirectSound object always stays inside the same x86 process.
inline void *OutputToken()
{
    static Byte marker;
    return &marker;
}
#else
void ProcessAudio(Packet &p, Packet &out);
void ConnectAudio(Stream callbacks);
void *Device();
#endif
} // namespace media
