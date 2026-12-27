#pragma once
namespace dao { namespace port { namespace audio {
// Borrowed identity of an event owned by the active audio renderer. Only
// that renderer can resolve the handle. Null denotes no active voice.
struct EventToken;
using EventHandle = EventToken *;

struct Point
{
    float x, y, z;
};

enum class Status { Ready, Busy, Failed };
enum class Attempt { Normal, Pcm16, Stereo };

class Output
{
  public:
    virtual ~Output() = default;
    virtual Status open(Attempt attempt, int channels) = 0;
    virtual void *deviceToken() = 0;
    virtual void update() = 0;
    virtual void listenerPosition(Point position) = 0;
    virtual void listenerOrientation(Point forward, Point up) = 0;
};

// Only device contention warrants the compatibility retries. Other failures
// should reach the caller without forcing driver format or speaker changes.
inline Status initialize(Output &device, int channels)
{
    Status result = device.open(Attempt::Normal, channels);
    if (result == Status::Busy)
        result = device.open(Attempt::Pcm16, channels);
    if (result == Status::Busy)
        result = device.open(Attempt::Stereo, channels);
    return result;
}

class Voice
{
  public:
    virtual ~Voice() = default;
    virtual bool start() = 0;
    virtual bool stop(bool immediate = false) = 0;
    virtual bool pause(bool value) = 0;
    virtual bool readGain(float &gain) = 0;
    virtual bool readPitch(float &pitch) = 0;
    virtual bool writeGain(float gain) = 0;
    virtual bool writePitch(float pitch) = 0;
    virtual void position(Point value) = 0;
    virtual void velocity(Point value) = 0;
    virtual void orientation(Point value) = 0;
    virtual void occlusion(float direct, float reverb) = 0;

    void changeGain(float gain)
    {
        float previous = 1.0f;
        if (readGain(previous) && previous != gain)
            writeGain(gain);
    }
    void changePitch(float pitch)
    {
        float previous = 1.0f;
        if (readPitch(previous) && previous != pitch)
            writePitch(pitch);
    }
};
}}} // namespace dao::port::audio
