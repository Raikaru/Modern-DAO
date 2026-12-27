#pragma once
#include "Port/Audio.h"
#include <fmod.hpp>
#include <fmod_event.hpp>

namespace dao { namespace port { namespace audio {
class FmodOutput final : public Output
{
    FMOD::System *system;
    FMOD::EventSystem *events;
    void *output;
    int &speakerMode;

  public:
    FmodOutput(FMOD::System *device, FMOD::EventSystem *bus, int &mode, void *token = nullptr)
        : system(device), events(bus), output(token), speakerMode(mode) {}

    Status open(Attempt attempt, int channels) override
    {
        if (!events || !system)
            return Status::Failed;
        FMOD_INITFLAGS flags = FMOD_INIT_SOFTWARE_OCCLUSION;
        switch (attempt)
        {
        case Attempt::Normal:
            if (system->setOutput(FMOD_OUTPUTTYPE_DSOUND) != FMOD_OK)
                output = nullptr;
            flags |= FMOD_INIT_VOL0_BECOMES_VIRTUAL;
            break;
        case Attempt::Pcm16:
            system->setSoftwareFormat(48000, FMOD_SOUND_FORMAT_PCM16, 0, 0, FMOD_DSP_RESAMPLER_LINEAR);
            break;
        case Attempt::Stereo:
            system->setSpeakerMode(FMOD_SPEAKERMODE_STEREO);
            speakerMode = FMOD_SPEAKERMODE_STEREO;
            break;
        }
        const auto result = events->init(channels, flags, output, FMOD_EVENT_INIT_NORMAL);
        if (result == FMOD_OK)
            return Status::Ready;
        return result == FMOD_ERR_OUTPUT_ALLOCATED ? Status::Busy : Status::Failed;
    }
    void *deviceToken() override
    {
        void *token = nullptr;
        if (system)
            system->getOutputHandle(&token);
        return token;
    }
    void update() override
    {
        if (events)
            events->update();
    }
    void listenerPosition(Point position) override
    {
        FMOD_VECTOR p{position.x, position.y, position.z};
        if (events)
            events->set3DListenerAttributes(0, &p, nullptr, nullptr, nullptr);
    }
    void listenerOrientation(Point forward, Point up) override
    {
        FMOD_VECTOR f{forward.x, forward.y, forward.z};
        FMOD_VECTOR u{up.x, up.y, up.z};
        if (events)
            events->set3DListenerAttributes(0, nullptr, nullptr, &f, &u);
    }
};

inline FmodOutput mixer(FMOD::System *system, FMOD::EventSystem *events, int &mode, void *output = nullptr)
{
    return FmodOutput(system, events, mode, output);
}

// The game owns the event. This view never transfers ownership or adds a
// reference. A null voice reports failure, so paused or unloaded content is safe.
class FmodVoice final : public Voice
{
    FMOD::Event *event;

  public:
    explicit FmodVoice(FMOD::Event *source) : event(source) {}
    bool start() override { return event && event->start() == FMOD_OK; }
    bool stop(bool immediate = false) override { return event && event->stop(immediate) == FMOD_OK; }
    bool pause(bool value) override { return event && event->setPaused(value) == FMOD_OK; }
    bool readGain(float &value) override { return event && event->getVolume(&value) == FMOD_OK; }
    bool readPitch(float &value) override
    {
        return event && event->getPitch(&value, FMOD_EVENT_PITCHUNITS_RAW) == FMOD_OK;
    }
    bool writeGain(float value) override { return event && event->setVolume(value) == FMOD_OK; }
    bool writePitch(float value) override
    {
        return event && event->setPitch(value, FMOD_EVENT_PITCHUNITS_RAW) == FMOD_OK;
    }
    void position(Point value) override
    {
        FMOD_VECTOR p{value.x, value.y, value.z};
        if (event)
            event->set3DAttributes(&p, nullptr, nullptr);
    }
    void velocity(Point value) override
    {
        FMOD_VECTOR v{value.x, value.y, value.z};
        if (event)
            event->set3DAttributes(nullptr, &v, nullptr);
    }
    void orientation(Point value) override
    {
        FMOD_VECTOR f{value.x, value.y, value.z};
        if (event)
            event->set3DAttributes(nullptr, nullptr, &f);
    }
    void occlusion(float direct, float reverb) override
    {
        if (event)
            event->set3DOcclusion(direct, reverb);
    }
};
inline FmodVoice voice(FMOD::Event *event) { return FmodVoice(event); }

inline EventHandle borrow(FMOD::Event *event)
{
    return reinterpret_cast<EventHandle>(event);
}

inline bool stopWithFade(EventHandle token, int milliseconds)
{
    if (!token)
        return false;
    auto *event = reinterpret_cast<FMOD::Event *>(token);
    event->setPropertyByIndex(FMOD_EVENTPROPERTY_FADEOUT, &milliseconds, true);
    return voice(event).stop();
}
}}} // namespace dao::port::audio
