#define DAO_BINK_EXPORTS
#include "media.h"
#include "video.h"

namespace video
{
struct Handle64 final : BINK
{
    Word id;
    std::vector<int> tracks;
    BINKFRAMEBUFFERS *registered = nullptr;
    Handle64() : BINK{}, id(0) {}

    void Position(Packet &in)
    {
        frameNum = in.U();
        lastFrameNum = in.U();
        if (in.Left()) {
            Check(registered, "Missing Bink frame buffer");
            registered->FrameNum = in.Size(BINKMAXFRAMEBUFFERS - 1);
        }
        in.End();
    }
};
static Handle64 &State(BINK *p)
{
    Check(p != nullptr, "Null Bink handle");
    return *static_cast<Handle64 *>(p);
}
static Packet Request(const Packet &in) { return media::Get().Request(in); }
static int Query(BINK *b, Word action)
{
    media::Access guard(media::Lock());
    return Request(Packet(action, State(b).id)).I();
}
static std::string FullPath(const char *file)
{
    // MoviePlayerInternal temporarily changes the working directory around
    // BinkOpen. Capture that directory in the parent before the call returns.
    DWORD n = GetFullPathNameA(file, 0, nullptr, nullptr);
    Check(n && n < 32768, "Bad movie path");
    std::vector<char> path(n);
    DWORD k = GetFullPathNameA(file,n,path.data(),nullptr);
    Check(k && k < n, "Cannot resolve movie path");
    return path.data();
}
} // namespace video
using namespace video;
extern "C" {

BINK *__stdcall BinkOpen(const char *name, unsigned flags)
{
    if (!name || !*name) return nullptr;
    try {
        media::Access guard(media::Lock());
        static Word next = 0;
        Check(next != UINT32_MAX, "Movie handle limit");
        auto b = std::make_unique<Handle64>();
        Packet p(Open, b->id = ++next);
        p.Text(FullPath(name).c_str());
        p.U(flags);
        auto r = Request(p);
        if (!r.Flag()) return nullptr;
        b->width = r.U(); b->height = r.U(); b->frames = r.U();
        b->frameNum = r.U(); b->lastFrameNum = r.U();
        b->frameRate = r.U(); b->frameRateDiv = r.U();
        b->tracks.resize(r.Size(256));
        r.Read(b->tracks.data(), b->tracks.size() * sizeof(int));
        b->soundTrackCount = int(b->tracks.size());
        b->soundTrackIds = b->tracks.data();
        r.End();
        return b.release();
    } catch (const std::exception &e) {
        OutputDebugStringA(e.what());
        return nullptr;
    }
}

void __stdcall BinkClose(BINK *b)
{
    if (!b) return;
    media::Access guard(media::Lock());
    std::unique_ptr<Handle64> movie(&State(b));
    try { Request(Packet(Close, movie->id)).End(); }
    catch (const std::exception &e) { OutputDebugStringA(e.what()); }
}

// DAO passes this address to BinkSetSoundSystem. The Win32 function is
// resolved and executed in the worker. There is no cross-process function
// pointer for clients that try to call the low-level device factory directly.
BINKSNDOPEN __stdcall BinkOpenDirectSound(unsigned)
{
    SetLastError(ERROR_NOT_SUPPORTED);
    return nullptr;
}

int __stdcall BinkSetSoundSystem(BINKSNDSYSOPEN open, void *param)
{
    if (open != BinkOpenDirectSound || (param && param != media::OutputToken())) return 0;
    media::Access guard(media::Lock());
    Packet p(Sound);
    p.Flag(param != nullptr);
    return Request(p).I();
}

void __stdcall BinkSetVolume(BINK *b, unsigned track, int volume)
{
    media::Access guard(media::Lock());
    Packet p(Volume, State(b).id);
    p.U(track); p.I(volume);
    Request(p).End();
}

void __stdcall BinkGetFrameBuffersInfo(BINK *b, BINKFRAMEBUFFERS *info)
{
    media::Access guard(media::Lock());
    auto r = Request(Packet(Info, State(b).id));
    BINKFRAMEBUFFERS s{};
    s.TotalFrames = r.I();
    s.YABufferWidth = r.U(); s.YABufferHeight = r.U();
    s.cRcBBufferWidth = r.U(); s.cRcBBufferHeight = r.U();
    s.FrameNum = r.U();
    Validate(s);
    for (int i = 0; i < s.TotalFrames; ++i)
        for (int plane = 0; plane < 4; ++plane)
            Plane(s.Frames[i], plane).Allocate = r.I();
    r.End();
    *info = s;
    State(b).registered = info;
}

void __stdcall BinkRegisterFrameBuffers(BINK *b, BINKFRAMEBUFFERS *info)
{
    media::Access guard(media::Lock());
    Validate(*info);
    State(b).registered = info;
}

void __stdcall BinkGetSummary(BINK *b, BINKSUMMARY *summary)
{
    media::Access guard(media::Lock());
    static_assert(sizeof(BINKSUMMARY) == 124);
    *summary = Request(Packet(Summary, State(b).id)).Get<BINKSUMMARY>();
}

unsigned __stdcall BinkGetKeyFrame(BINK *b, unsigned frame, int flags)
{
    media::Access guard(media::Lock());
    Packet p(Key, State(b).id);
    p.U(frame); p.I(flags);
    return Request(p).U();
}

void __stdcall BinkGoto(BINK *b, unsigned frame, int flags)
{
    media::Access guard(media::Lock());
    Packet p(Seek, State(b).id);
    p.U(frame); p.I(flags);
    auto r = Request(p);
    State(b).Position(r);
}

int __stdcall BinkPause(BINK *b, int pause)
{
    media::Access guard(media::Lock());
    Packet p(Pause, State(b).id);
    p.I(pause);
    return Request(p).I();
}
int __stdcall BinkWait(BINK *b) { return Query(b, Wait); }
int __stdcall BinkShouldSkip(BINK *b) { return Query(b, ShouldSkip); }

int __stdcall BinkDoFrame(BINK *b)
{
    media::Access guard(media::Lock());
    auto &movie = State(b);
    Packet p(Decode, movie.id);
    p.Flag(movie.registered != nullptr);
    auto r = Request(p);
    int rc = r.I();
    if (movie.registered) {
        auto &s = *movie.registered;
        s.FrameNum = r.Size(BINKMAXFRAMEBUFFERS - 1);
        Word written = r.Size(media::PictureBytes);
        Check(Transfer(s, media::Get().pictures.pixels, written, true) == written,
              "Video plane lengths disagree");
    }
    movie.Position(r);
    return rc;
}

void __stdcall BinkNextFrame(BINK *b)
{
    media::Access guard(media::Lock());
    auto r = Request(Packet(Next, State(b).id));
    State(b).Position(r);
}
} // extern C
