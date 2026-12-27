// Exercise the same movie calls on the local decoder and through the bridge.
// This test records measurements and hashes only. It does not export frames.
#include "video.h"
#include <fstream>
#include <iostream>

using namespace video;
using Movie = std::unique_ptr<BINK, decltype(&BinkClose)>;

static unsigned long long Hash(Surfaces &planes)
{
    auto &info = planes.info;
    Validate(info);
    std::uint64_t result = 14695981039346656037ull;
    for (int i = 0; i < 4; ++i) {
        auto &p = Plane(info.Frames[info.FrameNum], i);
        if (!p.Allocate) continue;
        auto *line = static_cast<Byte *>(p.Buffer);
        Check(line && p.BufferPitch >= Width(info,i), "Short plane");
        for (unsigned y = 0; y < Height(info,i); ++y, line += p.BufferPitch)
            for (unsigned x = 0; x < Width(info,i); ++x)
                result = (result ^ line[x]) * 1099511628211ull;
    }
    return result;
}

static void Test(const char *name, unsigned index, FILE *f)
{
    // Registered buffers must remain alive until after BinkClose.
    Surfaces surfaces;
    Movie movie(BinkOpen(name, BINKNOFRAMEBUFFERS), BinkClose);
    BINK *p = movie.get();
    Check(p, "Open movie");
    fprintf(stderr, "Clip %u %ux%u frames %u rate %u/%u tracks %d\n", index, p->width, p->height,
            p->frames, p->frameRate, p->frameRateDiv, p->soundTrackCount);
    Check(p->width && p->height && p->frames > 9 && p->frameRateDiv &&
          p->soundTrackCount >= 0 && p->soundTrackCount <= 256, "Invalid movie metadata");
    for (int i = 0; i < p->soundTrackCount; ++i) {
        Check(p->soundTrackIds, "Missing track identifiers");
        BinkSetVolume(p, p->soundTrackIds[i], 0);
    }
    auto &info = surfaces.info;
    BinkGetFrameBuffersInfo(p, &info);
    fprintf(stderr, "Slots %d current %u YA %ux%u chroma %ux%u\n",info.TotalFrames,info.FrameNum,
            info.YABufferWidth,info.YABufferHeight,info.cRcBBufferWidth,info.cRcBBufferHeight);
    surfaces.Allocate(64);
    Check(BinkPause(p, 1) && !BinkPause(p, 0), "Pause or resume");
    auto key = BinkGetKeyFrame(p, p->frames / 2, BINKGETKEYCLOSEST);
    Check(key >= 1 && key <= p->frames, "Key frame");
    for (int i = 0; i < 12; ++i) {
        if (i == 6) BinkGoto(p, key, BINKGOTOQUICKSOUND);
        if (i == 9) BinkGoto(p, 1, 0);
        BinkWait(p);
        BinkRegisterFrameBuffers(p, &info);
        int status = BinkDoFrame(p);
        BinkShouldSkip(p);
        auto hash = Hash(surfaces);
        fprintf(f,"%u,%d,%u,%u,%u,%u,%u,%u,%u,%u,%d,%u,%u,%d,%016llx\n",index,i,
                p->width,p->height,p->frames,p->frameRate,p->frameRateDiv,key,p->frameNum,
                p->lastFrameNum,p->soundTrackCount,info.TotalFrames,info.FrameNum,status,hash);
        fflush(f);
        if (i != 11) BinkNextFrame(p);
    }
    BINKSUMMARY stats{};
#ifdef _WIN64
    BinkGetSummary(p, &stats);
#else
    ReadSummary(p, stats);
#endif
    Check(stats.Width == p->width && stats.Height == p->height && stats.TotalPlayedFrames,
          "Movie summary");
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    try {
        std::ifstream list(argv[1]);
        std::unique_ptr<FILE, decltype(&fclose)> f(fopen(argv[2], "wb"), fclose);
        Check(list && f, "Movie test file");
        fprintf(f.get(), "movie,sample,width,height,length,rate,divisor,key,frame,last,tracks,slots,slot,decode,hash\n");
        std::string s;
        unsigned count = 0;
        BinkSetSoundSystem(BinkOpenDirectSound, nullptr);
        while (std::getline(list,s)) {
            if (s.empty()) continue;
            Test(s.c_str(), count, f.get());
            ++count;
        }
        Check(count > 0, "No movies");
        fprintf(stderr, "Decoded %u frames across %u movies\n", count * 12, count);
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Video test failed. %s\n", e.what());
        return 1;
    }
}
