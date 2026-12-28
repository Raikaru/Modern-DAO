#pragma once
#include "Port/Movie.h"
#if defined(DAO_LINUX_ENGINE)
#include "Port/LocationProvider.h"
#else
#include "Port/Providers/WindowsPath.h"
#endif
#include "Graphics/GraphicsDriver.h"
#include "BinkVideo.h"
#include <memory>
#include <utility>

namespace dao { namespace port { namespace movie {
using MovieHandle = std::unique_ptr<BINK, decltype(&BinkClose)>;

class BinkStream final : public Stream
{
    MovieHandle handle;
    std::unique_ptr<BinkVideo::FrameBuffers> buffers;

  public:
    explicit BinkStream(MovieHandle source) : handle(std::move(source)) {}
    ~BinkStream() override
    {
        handle.reset();
        discard();
    }

    Info info() const override
    {
        return {{handle->width, handle->height}, handle->frames, handle->frameRate, handle->frameRateDiv};
    }

    unsigned frame() const override { return handle->frameNum; }
    void setVolume(int volume) override
    {
        for (int i = 0; i < handle->soundTrackCount; ++i)
            BinkSetVolume(handle.get(), handle->soundTrackIds[i], volume);
    }
    void pause(bool paused) override { BinkPause(handle.get(), paused ? 1 : 0); }

    bool prepare() override
    {
        if (buffers)
            return true;
        auto *driver = Graphics::GetDirectDriver();
        if (!driver || !Graphics::GetSubmitDriver())
            return false;
        auto candidate = std::make_unique<BinkVideo::FrameBuffers>();
        auto &planes = candidate->info;
        BinkGetFrameBuffersInfo(handle.get(), &planes);
        if (planes.TotalFrames < 1 || planes.TotalFrames > BINKMAXFRAMEBUFFERS ||
            planes.FrameNum >= static_cast<unsigned>(planes.TotalFrames))
            return false;
        bool valid = BinkVideo::CreatePlaneTextures(driver, candidate.get()) != 0;
        // The legacy texture helper can return success with a null plane.
        // Its lock path unconditionally dereferences all three color planes.
        for (int i = 0; valid && i < planes.TotalFrames; ++i)
        {
            const auto &tex = candidate->textures[i];
            valid = tex.y && tex.cr && tex.cb && (!planes.Frames[i].APlane.Allocate || tex.alpha);
        }
        if (!valid)
        {
            BinkVideo::DestroyPlaneTextures(Graphics::GetSubmitDriver(), candidate.get());
            return false;
        }
        buffers = std::move(candidate);
        return true;
    }

    void discard() override
    {
        if (buffers)
        {
            if (auto *driver = Graphics::GetSubmitDriver())
                BinkVideo::DestroyPlaneTextures(driver, buffers.get());
            buffers.reset();
        }
    }
    bool ready() const override { return buffers != nullptr; }

    void restorePosition() override
    {
        BINKSUMMARY summary{};
        BinkGetSummary(handle.get(), &summary);
        BinkGoto(handle.get(), BinkGetKeyFrame(handle.get(), summary.TotalPlayedFrames, BINKGETKEYCLOSEST), 0);
    }
    bool waiting() override { return BinkWait(handle.get()) != 0; }

    void decode() override
    {
        BinkVideo::LockPlaneTextures(buffers.get());
        BinkRegisterFrameBuffers(handle.get(), &buffers->info);
        BinkDoFrame(handle.get());
        while (BinkShouldSkip(handle.get()) != 0)
        {
            BinkNextFrame(handle.get());
            BinkDoFrame(handle.get());
        }
        BinkVideo::UnlockPlaneTextures(buffers.get(), handle.get());
    }

    unsigned keyAfter(unsigned at) override
    {
        return BinkGetKeyFrame(handle.get(), at, BINKGETKEYNEXT | BINKGETKEYNOTEQUAL);
    }
    void restart() override
    {
        BinkGoto(handle.get(), BinkGetKeyFrame(handle.get(), 0, BINKGETKEYCLOSEST), 0);
    }
    void seek(unsigned key) override { BinkGoto(handle.get(), key, BINKGOTOQUICKSOUND); }
    void next() override { BinkNextFrame(handle.get()); }
    void draw(Graphics::GraphicsDriver &driver, const Placement &p) override
    {
        BinkVideo::DrawFrame(&driver, buffers.get(), handle->width, handle->height, p.x, p.y, p.scaleX, p.scaleY,
                             1.0f);
    }
};

class BinkMovies final : public Movies
{
  public:
    Stream *open(const wchar_t *path) override
    {
#if defined(DAO_LINUX_ENGINE)
        const auto name = paths::native(path);
#else
        const auto name = moviePath(path);
#endif
        if (name.empty())
            return nullptr;
        MovieHandle source(BinkOpen(name.c_str(), BINKNOFRAMEBUFFERS), &BinkClose);
        if (!source)
            return nullptr;
        auto stream = std::make_unique<BinkStream>(std::move(source));
        return stream->info().valid() ? stream.release() : nullptr;
    }

    int bindAudio(void *token) override
    {
        return token ? BinkSetSoundSystem(BinkOpenDirectSound, token) : -1;
    }
    void setup(Size display) override
    {
        if (auto *driver = Graphics::GetDirectDriver())
            BinkVideo::CreateDrawResources(driver, display.width, display.height);
    }
    void shutdown() override
    {
        if (auto *driver = Graphics::GetSubmitDriver())
            BinkVideo::ReleaseDrawResources(driver);
    }
};

inline Movies &provider()
{
    static BinkMovies movies;
    return movies;
}
}}} // namespace dao::port::movie
