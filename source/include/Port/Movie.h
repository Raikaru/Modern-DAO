#pragma once

#include <cstdint>

namespace Graphics
{
class GraphicsDriver;
}

namespace dao { namespace port { namespace movie {
struct Size
{
    unsigned width;
    unsigned height;
};

struct Info
{
    Size pixels;
    unsigned frames;
    unsigned rate;
    unsigned divisor;

    bool valid() const noexcept
    {
        return pixels.width && pixels.height && frames && rate && divisor;
    }

    float duration() const noexcept
    {
        return valid() ? frames / (static_cast<float>(rate) / divisor) : -1.0f;
    }
};

struct Placement
{
    float x = 0, y = 0;
    float scaleX = 1, scaleY = 1;
    float ratio = 1;
};

inline Placement layout(Size display, Size source, bool crop) noexcept
{
    Placement p;
    if (!source.width || !source.height || !display.width || !display.height)
        return p;
    const float w = static_cast<float>(display.width);
    const float h = static_cast<float>(display.height);
    p.ratio = (w / h) / (static_cast<float>(source.width) / source.height);
    const double ratio = p.ratio;
    if ((ratio > 1 && !crop) || (ratio < 1 && crop))
    {
        p.x = (w - static_cast<float>(w / ratio)) * 0.5f;
        p.scaleX = (w / source.width) / p.ratio;
        p.scaleY = h / source.height;
    }
    else
    {
        p.y = (h - static_cast<float>(h * ratio)) * 0.5f;
        p.scaleX = w / source.width;
        p.scaleY = (h / source.height) * p.ratio;
    }
    return p;
}

// The caller owns the stream. Frame numbers start at one. The last decoded
// picture remains drawable until close, even after advance() returns Finished.
class Stream
{
  public:
    virtual ~Stream() = default;
    virtual Info info() const = 0;
    virtual unsigned frame() const = 0;
    virtual void setVolume(int volume) = 0;
    virtual void pause(bool paused) = 0;
    virtual bool prepare() = 0;
    virtual void discard() = 0;
    virtual bool ready() const = 0;
    virtual void restorePosition() = 0;
    virtual bool waiting() = 0;
    virtual void decode() = 0;
    virtual unsigned keyAfter(unsigned frame) = 0;
    virtual void restart() = 0;
    virtual void seek(unsigned key) = 0;
    virtual void next() = 0;
    virtual void draw(Graphics::GraphicsDriver &driver, const Placement &placement) = 0;
};

class Movies
{
  public:
    virtual ~Movies() = default;
    virtual Stream *open(const wchar_t *path) = 0;
    virtual int bindAudio(void *deviceToken) = 0;
    virtual void setup(Size display) = 0;
    virtual void shutdown() = 0;
};

inline unsigned skipCount(const Info &info, unsigned frame, int keyInterval, float elapsed) noexcept
{
    if (keyInterval < 0 || !(elapsed > 0.0f) || !info.valid())
        return 0;

    // Preserve the original float arithmetic and round-to-nearest rule.
    // Discard out-of-range times before converting to an integer.
    const double target = info.rate * elapsed / info.divisor + 0.5;
    if (!(target >= 0 && target < 4294967296.0))
        return 0;
    const unsigned at = static_cast<unsigned>(target);
    if (at <= frame || at - frame <= static_cast<unsigned>(keyInterval))
        return 0;
    return at - frame;
}

enum class Result { Unavailable, Waiting, Playing, Finished };

inline Result advance(Stream &stream, bool noWait, bool loop, int interval, float elapsed)
{
    const Info info = stream.info();
    if (!stream.ready() || !info.valid())
        return Result::Unavailable;
    unsigned skip = 0;
    if (!noWait)
    {
        skip = skipCount(info, stream.frame(), interval, elapsed);
        if (stream.waiting())
            return Result::Waiting;
    }
    stream.decode();
    const unsigned current = stream.frame();
    if (current >= info.frames)
    {
        if (!loop)
            return Result::Finished;
        stream.restart();
    }
    else if (skip && skip <= 0xffffffffu - current)
    {
        const unsigned target = current + skip;
        const unsigned key = stream.keyAfter(target);
        if (key > target && key <= info.frames)
            stream.seek(key);
        else
            stream.next();
    }
    else
        stream.next();
    return Result::Playing;
}
}}} // namespace dao::port::movie
