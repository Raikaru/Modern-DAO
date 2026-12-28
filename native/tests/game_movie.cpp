// Exercise the local file decoder through the same ABI as the game.
// Keep all frame contents in memory and report only aggregate results.
#include "BINK.h"
#include <cstdio>
#include <memory>
#include <vector>

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    std::unique_ptr<BINK, decltype(&BinkClose)> video(BinkOpen(argv[1], BINKNOFRAMEBUFFERS), &BinkClose);
    if (!video || !video->frames) return 2;
    BINKFRAMEBUFFERS buffers{};
    BinkGetFrameBuffersInfo(video.get(), &buffers);
    if (buffers.TotalFrames != 1 || !buffers.YABufferWidth || !buffers.YABufferHeight) return 3;

    // Deliberately test a destination pitch larger than the image.
    const unsigned yStride = buffers.YABufferWidth + 16, cStride = buffers.cRcBBufferWidth + 16;
    const size_t ySize = size_t(yStride) * buffers.YABufferHeight;
    const size_t cSize = size_t(cStride) * buffers.cRcBBufferHeight;
    std::vector<unsigned char> pixels(ySize + 2 * cSize, 0xa5), first;
    auto &planes = buffers.Frames[0];
    planes.YPlane = {1, pixels.data(), yStride};
    planes.cBPlane = {1, pixels.data() + ySize, cStride};
    planes.cRPlane = {1, pixels.data() + ySize + cSize, cStride};
    BinkRegisterFrameBuffers(video.get(), &buffers);
    BinkPause(video.get(), 1);
    if (!BinkWait(video.get())) return 4;
    BinkPause(video.get(), 0);
    bool changed = false;
    for (unsigned n = 1; n <= video->frames; ++n) {
        if (BinkDoFrame(video.get()) || video->lastFrameNum != n) return 5;
        if (n == 1) first = pixels;
        else if (!changed) changed = pixels != first;
        if (pixels[ySize - 1] != 0xa5 || pixels[ySize + cSize - 1] != 0xa5 || pixels.back() != 0xa5) return 6;
        BinkNextFrame(video.get());
    }
    if (!changed || video->frameNum != 1 || BinkDoFrame(video.get()) || pixels != first) return 7;
    std::printf("%u frames, padded YUV planes, pause and rewind passed\n", video->frames);
}
