#include "media.h"
#include "video.h"

namespace video
{
struct Movie
{
    Surfaces surfaces;
    std::unique_ptr<BINK, decltype(&BinkClose)> movie{nullptr, BinkClose};
    bool registered = false;
};
using Library = std::map<Word, std::unique_ptr<Movie>>;

static void Position(Packet &out, const BINK &b)
{
    out.U(b.frameNum);
    out.U(b.lastFrameNum);
}

static void Describe(Packet &out, BINKFRAMEBUFFERS &info)
{
    Validate(info);
    out.I(info.TotalFrames);
    out.U(info.YABufferWidth);
    out.U(info.YABufferHeight);
    out.U(info.cRcBBufferWidth);
    out.U(info.cRcBBufferHeight);
    out.U(info.FrameNum);
    for (int i = 0; i < info.TotalFrames; ++i)
        for (int plane = 0; plane < 4; ++plane)
            out.I(Plane(info.Frames[i], plane).Allocate);
}

static void Process(Library &movies, media::Pictures &pictures, Packet &in, Packet &out)
{
    if (in.op == Sound) {
        bool useFMOD = in.Flag();
        out.I(BinkSetSoundSystem(BinkOpenDirectSound, useFMOD ? media::Device() : nullptr));
        return;
    }
    if (in.op == Open) {
        Check(in.id && !movies.count(in.id), "Repeated Bink handle");
        auto file = in.Text();
        auto flags = in.U();
        auto entry = std::make_unique<Movie>();
        entry->movie.reset(BinkOpen(file.c_str(), flags));
        BINK *b = entry->movie.get();
        out.Flag(b != nullptr);
        if (!b) return;
        out.U(b->width); out.U(b->height); out.U(b->frames);
        Position(out, *b);
        out.U(b->frameRate); out.U(b->frameRateDiv);
        out.U(Count(b->soundTrackCount, 256));
        out.Put(b->soundTrackIds, sizeof(int) * b->soundTrackCount);
        movies.emplace(in.id, std::move(entry));
        return;
    }
    Movie &state = *movies.at(in.id);
    BINK *b = state.movie.get();
    auto &info = state.surfaces.info;
    switch (in.op) {
    case Close:
        movies.erase(in.id);
        return;
    case Volume: {
        auto track = in.U();
        int volume = in.I();
        BinkSetVolume(b, track, volume);
        return;
    }
    case Info:
        if (!state.registered) {
            BinkGetFrameBuffersInfo(b, &info);
            state.surfaces.Allocate();
        }
        Describe(out, info);
        return;
    case Summary: {
        BINKSUMMARY summary{};
        ReadSummary(b, summary);
        out.Store(summary);
        return;
    }
    case Key: {
        auto frame = in.U();
        auto flags = in.I();
        out.U(BinkGetKeyFrame(b, frame, flags));
        return;
    }
    case Seek: {
        auto frame = in.U();
        auto flags = in.I();
        BinkGoto(b, frame, flags);
        break;
    }
    case Pause: out.I(BinkPause(b, in.I())); return;
    case Wait: out.I(BinkWait(b)); return;
    case Decode: {
        const bool haveSurface = in.Flag();
        if (haveSurface) {
            Validate(info);
            BinkRegisterFrameBuffers(b, &info);
            state.registered = true;
        }
        out.I(BinkDoFrame(b));
        if (haveSurface) {
            out.U(info.FrameNum);
            out.U(Transfer(info, pictures.pixels, media::PictureBytes, false));
        }
        break;
    }
    case ShouldSkip: out.I(BinkShouldSkip(b)); return;
    case Next: BinkNextFrame(b); break;
    default: throw std::runtime_error("Unknown Bink operation");
    }
    Position(out, *b);
    if (state.registered) out.U(info.FrameNum);
}
} // namespace video

static HANDLE Inherited(const char *s)
{
    char *end = nullptr;
    auto n = std::strtoul(s, &end, 10);
    wire::Check(n && !*end, "Invalid media worker startup");
    return reinterpret_cast<HANDLE>(UINT_PTR(n));
}

int main(int argc, char **argv)
{
    if (argc != 5 || std::strcmp(argv[1], "--stdio")) return 2;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    try {
        media::ConnectAudio({Inherited(argv[2]), Inherited(argv[3])});
        media::Pictures pictures(Inherited(argv[4]));
        video::Library movies;
        wire::Stream::Standard().Serve([&](wire::Packet &in, wire::Packet &out) {
            if (in.op >= video::Sound && in.op < video::Last)
                video::Process(movies, pictures, in, out);
            else
                media::ProcessAudio(in, out);
        });
        return 0;
    } catch (const std::exception &) { return 1; }
}
