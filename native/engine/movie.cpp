// Local-file Bink video through libavformat and libavcodec. The engine
// uploads planar Y, Cr and Cb textures. The first audio track plays through
// SDL; no DirectSound device is exposed.
#include "BINK.h"
#include <SDL.h>
#include <vector>
#include <chrono>
#include <memory>
#include <filesystem>
#include <algorithm>
extern "C"
{
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}
namespace
{
using Clock = std::chrono::steady_clock;
struct Decoder : BINK
{
    AVFormatContext *input = nullptr;
    AVCodecContext *codec = nullptr;
    AVPacket *packet = av_packet_alloc();
    AVFrame *image = av_frame_alloc();
    AVStream *video = nullptr, *audio = nullptr;
    AVCodecContext *audioCodec = nullptr;
    AVFrame *samples = av_frame_alloc();
    SDL_AudioDeviceID speaker = 0;
    std::vector<float> mixed;
    float gain = 1;
    int track = 0;
    BINKFRAMEBUFFERS *planes = nullptr;
    Clock::time_point start{}, pauseTime{};
    unsigned first = 1, played = 0;
    bool paused = false, started = false, failed = false;
    Decoder() : BINK{}
    {
    }
    ~Decoder()
    {
        if (speaker)
            SDL_CloseAudioDevice(speaker);
        av_frame_free(&samples);
        avcodec_free_context(&audioCodec);
        av_frame_free(&image);
        av_packet_free(&packet);
        avcodec_free_context(&codec);
        avformat_close_input(&input);
    }
    bool open(const char *file)
    {
        if (!file || !image || !packet)
            return false;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(file, ec))
            return false;
        auto *format = av_find_input_format("bink");
        if (!format)
            return false;
        AVDictionary *options = nullptr;
        av_dict_set(&options, "protocol_whitelist", "file", 0);
        int rc = avformat_open_input(&input, file, format, &options);
        av_dict_free(&options);
        if (rc < 0 || !input->nb_streams)
            return false;
        video = input->streams[0];
        auto *params = video->codecpar;
        if (params->codec_id != AV_CODEC_ID_BINKVIDEO || params->width <= 0 || params->height <= 0 ||
            params->width > 8192 || params->height > 8192 || video->duration <= 0 || video->duration > INT_MAX ||
            video->time_base.num <= 0 || video->time_base.den <= 0)
            return false;
        auto *impl = avcodec_find_decoder(AV_CODEC_ID_BINKVIDEO);
        if (!impl)
            return false;
        codec = avcodec_alloc_context3(impl);
        if (!codec || avcodec_parameters_to_context(codec, params) < 0 || avcodec_open2(codec, impl, nullptr) < 0)
            return false;
        width = params->width;
        height = params->height;
        frames = unsigned(video->duration);
        frameRate = video->time_base.den;
        frameRateDiv = video->time_base.num;
        frameNum = 1;
        openAudio();
        return true;
    }
    // A movie without a usable track or device still plays, silently.
    void openAudio()
    {
        int index = av_find_best_stream(input, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (index < 0 || !samples)
            return;
        auto *params = input->streams[index]->codecpar;
        auto *impl = avcodec_find_decoder(params->codec_id);
        if (!impl)
            return;
        audioCodec = avcodec_alloc_context3(impl);
        if (!audioCodec || avcodec_parameters_to_context(audioCodec, params) < 0 ||
            avcodec_open2(audioCodec, impl, nullptr) < 0 || SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
            return;
        SDL_AudioSpec want{};
        want.freq = audioCodec->sample_rate;
        want.format = AUDIO_F32SYS;
        want.channels = Uint8(audioCodec->ch_layout.nb_channels);
        want.samples = 1024;
        speaker = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0); // opens paused
        if (!speaker)
            return;
        audio = input->streams[index];
        soundTrackCount = 1;
        soundTrackIds = &track;
    }
    void updateSpeaker()
    {
        if (speaker)
            SDL_PauseAudioDevice(speaker, paused || !started);
    }
    // Queue one audio packet. The device's buffer keeps it in step with video.
    void play()
    {
        if (avcodec_send_packet(audioCodec, packet) < 0)
            return;
        while (avcodec_receive_frame(audioCodec, samples) >= 0)
        {
            const bool planar = samples->format == AV_SAMPLE_FMT_FLTP;
            const int channels = samples->ch_layout.nb_channels;
            if ((!planar && samples->format != AV_SAMPLE_FMT_FLT) || channels != audioCodec->ch_layout.nb_channels)
                continue;
            // After a seek, drop sound from before the frame being sought.
            if (samples->pts != AV_NOPTS_VALUE &&
                samples->pts * av_q2d(audio->time_base) + double(samples->nb_samples) / audioCodec->sample_rate <
                    (frameNum - 1.0) * frameRateDiv / frameRate)
                continue;
            mixed.resize(size_t(samples->nb_samples) * channels);
            for (int i = 0; i < samples->nb_samples; ++i)
                for (int c = 0; c < channels; ++c)
                {
                    auto *from = reinterpret_cast<const float *>(samples->extended_data[planar ? c : 0]);
                    mixed[size_t(i) * channels + c] = gain * from[planar ? i : i * channels + c];
                }
            SDL_QueueAudio(speaker, mixed.data(), Uint32(mixed.size() * sizeof(float)));
        }
    }
    double timeOf(unsigned n) const
    {
        return (double(n) - first) * frameRateDiv / frameRate;
    }
    double elapsed() const
    {
        return std::chrono::duration<double>((paused ? pauseTime : Clock::now()) - start).count();
    }
    void seek(unsigned n)
    {
        n = std::clamp(n, 1u, frames);
        if (av_seek_frame(input, video->index, n - 1, AVSEEK_FLAG_BACKWARD) < 0)
        {
            failed = true;
            return;
        }
        avcodec_flush_buffers(codec);
        if (speaker)
        {
            avcodec_flush_buffers(audioCodec);
            SDL_ClearQueuedAudio(speaker);
        }
        frameNum = first = n;
        lastFrameNum = 0;
        started = false;
        failed = false;
        updateSpeaker();
        av_frame_unref(image);
    }
    bool read()
    {
        if (failed)
            return false;
        if (lastFrameNum == frameNum && image->data[0])
            return true;
        while (av_read_frame(input, packet) >= 0)
        {
            if (packet->stream_index != video->index)
            {
                if (speaker && packet->stream_index == audio->index)
                    play();
                av_packet_unref(packet);
                continue;
            }
            int rc = avcodec_send_packet(codec, packet);
            av_packet_unref(packet);
            if (rc < 0 || avcodec_receive_frame(codec, image) < 0)
                return false;
            if (image->pts != AV_NOPTS_VALUE && image->pts < frameNum - 1)
                continue;
            if ((image->format != AV_PIX_FMT_YUV420P && image->format != AV_PIX_FMT_YUVA420P) ||
                unsigned(image->width) != width || unsigned(image->height) != height)
                return false;
            if (!started)
            {
                started = true;
                first = frameNum;
                start = pauseTime = Clock::now();
                updateSpeaker();
            }
            lastFrameNum = frameNum;
            ++played;
            return true;
        }
        return false;
    }
    bool copy(const BINKPLANE &plane, unsigned index, unsigned w, unsigned h)
    {
        if (!plane.Buffer || plane.BufferPitch < w || !image->data[index] ||
            std::abs(image->linesize[index]) < int(w))
            return false;
        auto *out = static_cast<unsigned char *>(plane.Buffer);
        for (unsigned y = 0; y < h; ++y)
            memcpy(out + size_t(y) * plane.BufferPitch, image->data[index] + ptrdiff_t(y) * image->linesize[index],
                   w);
        return true;
    }
    bool decode()
    {
        if (!planes || !read())
            return false;
        auto &f = planes->Frames[0];
        unsigned w = (width + 1) / 2, h = (height + 1) / 2;
        return copy(f.YPlane, 0, width, height) && copy(f.cBPlane, 1, w, h) && copy(f.cRPlane, 2, w, h);
    }
};
Decoder &state(BINK *b)
{
    return *static_cast<Decoder *>(b);
}
} // namespace
BINK *BinkOpen(const char *name, unsigned)
{
    auto d = std::make_unique<Decoder>();
    if (!d->open(name))
        return nullptr;
    return d.release();
}
void BinkClose(BINK *b)
{
    delete static_cast<Decoder *>(b);
}
BINKSNDOPEN BinkOpenDirectSound(unsigned)
{
    return nullptr;
}
int BinkSetSoundSystem(BINKSNDSYSOPEN, void *)
{
    return 0;
}
void BinkSetVolume(BINK *b, unsigned, int volume)
{
    state(b).gain = std::clamp(volume / 32768.0f, 0.0f, 2.0f); // 0x8000 is full
}
void BinkGetFrameBuffersInfo(BINK *b, BINKFRAMEBUFFERS *i)
{
    *i = {};
    i->TotalFrames = 1;
    i->YABufferWidth = b->width;
    i->YABufferHeight = b->height;
    i->cRcBBufferWidth = (b->width + 1) / 2;
    i->cRcBBufferHeight = (b->height + 1) / 2;
    i->Frames[0].YPlane.Allocate = i->Frames[0].cRPlane.Allocate = i->Frames[0].cBPlane.Allocate = 1;
}
void BinkRegisterFrameBuffers(BINK *b, BINKFRAMEBUFFERS *i)
{
    state(b).planes = i;
}
void BinkGetSummary(BINK *b, BINKSUMMARY *s)
{
    *s = {};
    s->Width = b->width;
    s->Height = b->height;
    s->TotalFrames = b->frames;
    s->FileFrameRate = s->FrameRate = b->frameRate;
    s->FileFrameRateDiv = s->FrameRateDiv = b->frameRateDiv;
    s->TotalPlayedFrames = state(b).played;
}
unsigned BinkGetKeyFrame(BINK *b, unsigned at, int flags)
{
    auto *stream = state(b).video;
    at = std::clamp(at, 1u, b->frames);
    auto *prev = avformat_index_get_entry_from_timestamp(stream, at - 1, AVSEEK_FLAG_BACKWARD);
    auto *next = avformat_index_get_entry_from_timestamp(stream, at - 1 + !!(flags & BINKGETKEYNOTEQUAL), 0);
    unsigned l = prev ? unsigned(prev->timestamp) + 1 : 1;
    unsigned r = next ? unsigned(next->timestamp) + 1 : b->frames;
    if (flags & BINKGETKEYNEXT)
        return r;
    return (flags & BINKGETKEYCLOSEST) && next && r - at < at - l ? r : l;
}
void BinkGoto(BINK *b, unsigned frame, int)
{
    state(b).seek(frame);
}
int BinkPause(BINK *b, int pause)
{
    auto &d = state(b);
    if (pause && !d.paused)
        d.pauseTime = Clock::now();
    if (!pause && d.paused)
        d.start += Clock::now() - d.pauseTime;
    d.paused = pause != 0;
    d.updateSpeaker();
    return d.paused;
}
int BinkWait(BINK *b)
{
    auto &d = state(b);
    return d.paused || (d.started && d.elapsed() < d.timeOf(d.frameNum));
}
int BinkDoFrame(BINK *b)
{
    auto &d = state(b);
    if (d.decode())
        return 0;
    d.failed = true;
    d.frameNum = d.frames;
    return 1;
}
int BinkShouldSkip(BINK *b)
{
    auto &d = state(b);
    return !d.failed && !d.paused && d.started && d.frameNum < d.frames && d.elapsed() > d.timeOf(d.frameNum + 1);
}
void BinkNextFrame(BINK *b)
{
    auto &d = state(b);
    if (d.frameNum == d.frames)
        d.seek(1);
    else
        ++d.frameNum;
}
