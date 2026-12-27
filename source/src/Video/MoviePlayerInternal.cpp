// The original translation unit of the object 0x00468250..0x00469470 (tools/tu_map.py), functions in exe order
// (tools/tu_restore.py).

#include "PCH/GraphicsPCH.h"
#include "Graphics/GraphicsDriver.h"
#include <memory>
#include "Multithreading/ScopedLock.h"
#include "ECFileAccess/Aliases.h"
#include "Renderer/MoviePlayerInternal.h"
#include "Port/MovieProvider.h"

// FUNCTION: 0x00468250
int Renderer::MoviePlayerInternal::SetDirectSound(void *sound)
{
    return movies->bindAudio(sound);
}

// FUNCTION: 0x00468270
void Renderer::MoviePlayerInternal::ApplyVolume()
{
    if (stream)
        stream->setVolume(hasVolume ? volume : 0);
}

// FUNCTION: 0x004682D0
void Renderer::MoviePlayerInternal::SetCropToFill(bool cover)
{
    {
        Multithreading::ScopedLock lock(&mutex, true);
        cropToFill = cover;
    }
}

// FUNCTION: 0x00468300
void Renderer::MoviePlayerInternal::CreateFrameBuffers()
{
    Multithreading::ScopedLock lock(&mutex, true);
    if (stream && driver && !stream->ready() && !stream->prepare())
        Stop();
}

// FUNCTION: 0x004683C0
void Renderer::MoviePlayerInternal::DestroyFrameBuffers()
{
    Multithreading::ScopedLock lock(&mutex, true);
    if (stream)
        stream->discard();
}

// FUNCTION: 0x00468450
inline Graphics::IMoviePlayer::~IMoviePlayer()
{
}

// FUNCTION: 0x00468480
bool Renderer::MoviePlayerInternal::IsPlaying()
{
    bool result;
    {
        Multithreading::ScopedLock lock(&mutex, true);
        result = playing;
    }
    return result;
}

// FUNCTION: 0x004684B0
void Renderer::MoviePlayerInternal::SetHidden(bool suspended)
{
    Multithreading::ScopedLock lock(&mutex, true);
    hidden = suspended;
}

// FUNCTION: 0x004684E0
void Renderer::MoviePlayerInternal::Pause(bool pause)
{
    Multithreading::ScopedLock lock(&mutex, true);
    if (stream)
        stream->pause(pause);
}

// FUNCTION: 0x00468520
void Renderer::MoviePlayerInternal::Close()
{
    Multithreading::ScopedLock lock(&mutex, true);
    delete stream;
    stream = nullptr;
    looping = false;
    playing = false;
}

// FUNCTION: 0x004685A0
bool Renderer::MoviePlayerInternal::Update(bool noWait)
{
    using ::dao::port::movie::Result;
    Multithreading::ScopedLock lock(&mutex, true);
    driver = Graphics::GetCurrentDriver();
    if (!stream || !stream->ready())
        return false;
    if (hidden)
        return true;
    const auto step = ::dao::port::movie::advance(*stream, noWait, looping, keyFrameInterval, elapsedTime);
    if (step == Result::Finished || step == Result::Unavailable)
        playing = false;
    return step != Result::Unavailable;
}

// FUNCTION: 0x004687A0
void Renderer::MoviePlayerInternal::Draw()
{
    Multithreading::ScopedLock lock(&mutex, true);
    if (hidden)
        return;
    driver = Graphics::GetCurrentDriver();
    if (driver)
    {
        driver->SetClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        driver->Clear(1);
        if (stream && stream->ready())
            stream->draw(*driver, {offsetX, offsetY, scaleX, scaleY, aspectRatio});
    }
    if (!playing)
        Close();
}

// FUNCTION: 0x004688A0
void Renderer::MoviePlayerInternal::OnDeviceReset()
{
    Multithreading::ScopedLock lock(&mutex, true);
    if (!driver)
        return;
    const bool restore = stream && stream->ready();
    if (restore)
        stream->discard();
    movies->shutdown();
    const auto display = driver->GetDisplaySettings();
    movies->setup({static_cast<unsigned>(display.width), static_cast<unsigned>(display.height)});
    if (restore)
    {
        if (!stream->prepare())
        {
            Close();
            return;
        }
        UpdatePlacement();
        stream->restorePosition();
    }
}

// FUNCTION: 0x004689F0
void Renderer::MoviePlayerInternal::SetElapsedTime(float seconds)
{
    Multithreading::ScopedLock lock(&mutex, true);
    elapsedTime = seconds;
}

// FUNCTION: 0x00468A20
void Renderer::MoviePlayerInternal::Stop()
{
    {
        Multithreading::ScopedLock lock(&mutex, true);
        Close();
    }
}

// FUNCTION: 0x00468A90
void Renderer::MoviePlayerInternal::UpdatePlacement()
{
    const auto display = driver->GetDisplaySettings();
    const auto p = ::dao::port::movie::layout(
        {static_cast<unsigned>(display.width), static_cast<unsigned>(display.height)}, stream->info().pixels,
        cropToFill);
    offsetX = p.x;
    offsetY = p.y;
    scaleX = p.scaleX;
    scaleY = p.scaleY;
    aspectRatio = p.ratio;
}

// FUNCTION: 0x00468BF0
float Renderer::MoviePlayerInternal::GetDuration(const ECBase::ECString &name)
{
    Multithreading::ScopedLock lock(&mutex, true);
    const auto path = ECFileAccess::Aliases::Get()->Path(name);
    std::unique_ptr<::dao::port::movie::Stream> probe(movies->open(path.c_str()));
    return probe ? probe->info().duration() : -1.0f;
}

// FUNCTION: 0x00468D00
Renderer::MoviePlayerInternal::MoviePlayerInternal(Graphics::GraphicsDriver *renderer)
    : driver(renderer), mutex(true, 0), stream(nullptr), movies(&::dao::port::movie::provider()), scaleX(1.0f), scaleY(1.0f), offsetX(0.0f),
      offsetY(0.0f), aspectRatio(1.0f), cropToFill(false), playing(false), looping(false), hidden(false),
      elapsedTime(0.0f), volume(0x8000), hasVolume(true), preloaded(0)
{
    Multithreading::ScopedLock lock(&mutex, true);
    const auto display = driver->GetDisplaySettings();
    movies->setup({static_cast<unsigned>(display.width), static_cast<unsigned>(display.height)});
}

// FUNCTION: 0x00468E10
inline void Renderer::MoviePlayerInternal::SetSoundEnabled(bool enabled)
{
    hasVolume = enabled;
}

// folded in the exe with Graphics::TemplateShaderParamRef<Math::Vector4f>::SetValueReference (0x00510400)
void Renderer::MoviePlayerInternal::SetVolume(int volume)
{
    this->volume = volume;
}

// FUNCTION: 0x00468E20
bool Renderer::MoviePlayerInternal::Preload(ECBase::ECString *name)
{
    Multithreading::ScopedLock lock(&mutex, true);
    if (!name || !driver)
        return false;
    const auto path = ECFileAccess::Aliases::Get()->Path(*name);
    if (preloaded.HasKey(path))
        return true;
    std::unique_ptr<::dao::port::movie::Stream> candidate(movies->open(path.c_str()));
    if (!candidate || !preloaded.Insert(path, candidate.get()))
        return false;
    candidate.release();
    return true;
}

// FUNCTION: 0x00468F20
void Renderer::MoviePlayerInternal::ClearPreloaded()
{
    Multithreading::ScopedLock lock(&mutex, true);
    for (auto cursor = preloaded.First(); cursor.second; preloaded.Next(cursor))
        delete preloaded.GetValue(cursor);
    preloaded.clear();
}

// FUNCTION: 0x00469070
Renderer::MoviePlayerInternal::~MoviePlayerInternal()
{
    Multithreading::ScopedLock lock(&mutex, true);
    Stop();
    ClearPreloaded();
    movies->shutdown();
    driver = 0;
}

// FUNCTION: 0x00469120
void Renderer::MoviePlayerInternal::OpenMovie(const ECBase::ECString &path, bool loop)
{
    Multithreading::ScopedLock lock(&mutex, true);
    keyFrameInterval = -1;
    if (preloaded.HasKey(path))
    {
        stream = preloaded[path];
        preloaded.erase(path);
    }
    else
        stream = movies->open(path.c_str());
    if (!stream)
        return;
    UpdatePlacement();
    playing = true;
    looping = loop;
    const unsigned key = stream->keyAfter(1);
    if (key > 1 && key <= 0x80000000u)
        keyFrameInterval = static_cast<int>(key - 1);
}

// FUNCTION: 0x00469390
bool Renderer::MoviePlayerInternal::Play(const ECBase::ECString &name, bool loop)
{
    Multithreading::ScopedLock lock(&mutex, true);
    Stop();
    elapsedTime = 0.0f;
    if (!driver)
        return false;
    const auto path = ECFileAccess::Aliases::Get()->Path(name);
    OpenMovie(path, loop);
    CreateFrameBuffers();
    ApplyVolume();
    return playing;
}
