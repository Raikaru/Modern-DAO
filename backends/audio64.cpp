// AMD64 side of the game's FMOD Ex 4.24 interface. Virtual event interfaces
// use compiler-generated vtables from the local SDK. Low-level FMOD handles
// remain opaque and are never dereferenced or truncated to x86 pointers.
#include "audio.h"
#include <set>
#include <thread>

namespace audio
{
struct Opaque { Word token; };
template<class T> struct Local { using Type = Opaque; };
struct Proxies
{
    std::map<const void *, Word> ids;
    std::map<Word, std::shared_ptr<void>> objects;
    std::set<std::string> strings;
    std::map<Word, FMOD_GUID> guids;

    Word Id(const void *ptr) const { return ptr ? ids.at(ptr) : 0; }
    template<class T> T *Get(Word id)
    {
        if (!id) return nullptr;
        auto &ptr = objects[id];
        if (!ptr) {
            using Native = typename Local<T>::Type;
            if constexpr (std::is_same_v<Native, Opaque>) {
                ptr = std::make_shared<Opaque>(Opaque{id});
            } else {
                std::shared_ptr<T> impl = std::make_shared<Native>();
                ptr = std::move(impl);
            }
            ids.emplace(ptr.get(), id);
        }
        return static_cast<T *>(ptr.get());
    }
    char *Text(Data &in)
    {
        if (!in.Flag()) return nullptr;
        auto it = strings.emplace(in.Text()).first;
        return const_cast<char *>(it->c_str());
    }
};
Proxies proxies;

struct Files
{
    FMOD_FILE_OPENCALLBACK open = nullptr;
    FMOD_FILE_CLOSECALLBACK close = nullptr;
    FMOD_FILE_READCALLBACK read = nullptr;
    FMOD_FILE_SEEKCALLBACK seek = nullptr;
};
struct File
{
    Files io;
    void *handle = nullptr, *user = nullptr;
};
struct Selection
{
    Event *event;
    FMOD_EVENT_CALLBACK fn;
    void *user;
};

// The DLL has a single client in the game. FMOD may read on a secondary
// thread while the primary thread is waiting for a call to return. Never
// take the main media lock from the callback dispatcher.
struct Callbacks
{
    std::mutex lock;
    Files current;
    std::map<Word, File> opened;
    std::map<Word, Selection> registered;
    Word next = 1;

    Files Exchange(Files io)
    {
        std::lock_guard<std::mutex> guard(lock);
        std::swap(io,current);
        return io;
    }
    void Dispatch(Packet &p, Packet &out)
    {
        switch (p.op) {
        case FileOpen: {
            File file;
            {
                std::lock_guard<std::mutex> guard(lock);
                file.io = current;
            }
            int unicode = p.I();
            std::string path;
            Bytes wide;
            if (unicode) {
                wide = p.Blob();
                Check(wide.size() >= 2 && wide.size() % 2 == 0 &&
                      !wide.back() && !wide[wide.size()-2], "Bad Unicode path");
            } else path = p.Text();
            auto name = unicode ? reinterpret_cast<const char *>(wide.data()) : path.c_str();
            unsigned size = 0;
            auto status = file.io.open ? file.io.open(name, unicode, &size, &file.handle, &file.user)
                                       : FMOD_ERR_FILE_BAD;
            out.Store(status);
            if (status == FMOD_OK) {
                Check(next != 0, "FMOD file id overflow");
                opened.emplace(next,file);
                out.U(size);
                out.U(next++);
            }
            return;
        }
        case FileClose: {
            auto file = opened.at(p.id);
            opened.erase(p.id);
            out.Store(file.io.close(file.handle, file.user));
            return;
        }
        case FileRead: {
            auto &file = opened.at(p.id);
            auto bytes = p.Size(ReadChunk);
            Bytes buffer(bytes);
            unsigned actual = 0;
            auto status = file.io.read(file.handle, buffer.data(), bytes, &actual, file.user);
            out.Store(status);
            out.Blob(buffer.data(),Count(actual,bytes));
            return;
        }
        case FileSeek: {
            auto &file = opened.at(p.id);
            out.Store(file.io.seek(file.handle, p.U(), file.user));
            return;
        }
        case SelectSound: {
            String name(p);
            int choice = p.I();
            Selection entry{};
            {
                std::lock_guard<std::mutex> guard(lock);
                auto it = registered.find(p.id);
                if (it != registered.end()) entry = it->second;
            }
            auto result = entry.fn ? entry.fn(reinterpret_cast<FMOD_EVENT *>(entry.event),
                    FMOD_EVENT_CALLBACKTYPE_SOUNDDEF_SELECTINDEX,
                    const_cast<char *>(name.Ptr()), &choice, entry.user) : FMOD_ERR_INVALID_HANDLE;
            out.Store(result);
            if (result == FMOD_OK) out.I(choice);
            return;
        }
        default: throw std::runtime_error("Unknown FMOD callback");
        }
    }
};
std::shared_ptr<Callbacks> reverse = std::make_shared<Callbacks>();

void ResetClient()
{
    std::lock_guard<std::mutex> guard(reverse->lock);
    reverse->registered.clear();
    reverse->current = {};
    proxies = {};
}

thread_local bool onCallbackThread = false;
template<class F> FMOD_RESULT Guard(F run) noexcept
{
    if (onCallbackThread) return FMOD_ERR_UNSUPPORTED;
    try {
        media::Access hold(media::Lock());
        return run();
    } catch (const std::out_of_range &) {
        return FMOD_ERR_INVALID_HANDLE;
    } catch (const std::exception &e) {
        OutputDebugStringA(e.what());
        return FMOD_ERR_INTERNAL;
    }
}
Packet Request(const Packet &p) { return media::Get().Request(p); }
FMOD_RESULT Simple(const Packet &p)
{
    auto r = Request(p);
    auto status = Result(r);
    r.End();
    return status;
}

FMOD_RESULT Call_System_setFileSystem(System *sys, FMOD_FILE_OPENCALLBACK open,
        FMOD_FILE_CLOSECALLBACK close, FMOD_FILE_READCALLBACK read, FMOD_FILE_SEEKCALLBACK seek,
        int blockalign)
{
    if ((open || close || read || seek) && !(open && close && read && seek))
        return FMOD_ERR_INVALID_PARAM;
    Packet p(System_setFileSystem, proxies.Id(sys));
    p.Flag(open != nullptr); p.I(blockalign);
    Files previous = reverse->Exchange({open,close,read,seek});
    auto status = Simple(p);
    if (status != FMOD_OK) reverse->Exchange(previous);
    return status;
}
FMOD_RESULT Call_System_setAdvancedSettings(System *sys, FMOD_ADVANCEDSETTINGS *a)
{
    if (!a || a->cbsize != sizeof(*a)) return FMOD_ERR_INVALID_PARAM;
    if (a->ASIONumChannels || a->ASIOChannelList || a->ASIOSpeakerList || a->debugLogFilename)
        return FMOD_ERR_UNSUPPORTED;
    Packet p(System_setAdvancedSettings, proxies.Id(sys));
    EncodeAdvanced(p,*a);
    return Simple(p);
}
FMOD_RESULT Call_System_getOutputHandle(System *sys, void **handle)
{
    if (!handle) return FMOD_ERR_INVALID_PARAM;
    auto r = Request(Packet(System_getOutputHandle,proxies.Id(sys)));
    auto status = Result(r);
    if (status == FMOD_OK) *handle = r.Flag() ? media::OutputToken() : nullptr;
    r.End();
    return status;
}
FMOD_RESULT Call_EventSystem_init(EventSystem *sys, int n, FMOD_INITFLAGS flags,
                                  void *window, FMOD_EVENT_INITFLAGS eventFlags)
{
    auto value = reinterpret_cast<UINT_PTR>(window);
    if (value > UINT32_MAX && value >> 32 != UINT32_MAX) return FMOD_ERR_UNSUPPORTED;
    Packet p(EventSystem_init,proxies.Id(sys));
    p.I(n); p.U(flags); p.U(Word(value)); p.U(eventFlags);
    return Simple(p);
}
FMOD_RESULT Call_EventSystem_getInfo(EventSystem *sys, FMOD_EVENT_SYSTEMINFO *info)
{
    if (!info) return FMOD_ERR_INVALID_PARAM;
    if (info->playingevents) return FMOD_ERR_UNSUPPORTED;
    Packet p(EventSystem_getInfo,proxies.Id(sys));
    p.U(info->wavebankinfo ? Count(info->maxwavebanks,MaxBanks) : 0);
    auto r = Request(p);
    auto status = Result(r);
    if (status == FMOD_OK) {
        info->numevents = r.I();
        info->numinstances = r.I();
        info->numplayingevents = r.I();
        ReceiveBanks(r,*info);
    }
    r.End();
    return status;
}
FMOD_RESULT Call_Event_getInfo(Event *event, int *index, char **name, FMOD_EVENT_INFO *info)
{
    if (info && info->instances) return FMOD_ERR_UNSUPPORTED;
    Packet p(Event_getInfo,proxies.Id(event));
    p.Flag(index != nullptr); p.Flag(name != nullptr); p.Flag(info != nullptr);
    p.U(info && info->wavebankinfo ? Count(info->maxwavebanks, MaxBanks) : 0);
    auto r = Request(p);
    auto status = Result(r);
    if (status == FMOD_OK) {
        if (index) *index = r.I();
        if (name) *name = proxies.Text(r);
        if (info) {
            info->memoryused = r.I(); info->positionms = r.I(); info->lengthms = r.I();
            info->channelsplaying = r.I(); info->instancesactive = r.I(); info->projectid = r.U();
            info->systemid = r.U(); info->audibility = r.F(); info->numinstances = r.I();
            if (r.Flag()) {
                info->guid = &proxies.guids[p.id];
                *info->guid = r.Get<FMOD_GUID>();
            } else info->guid = nullptr;
            ReceiveBanks(r,*info);
        }
    }
    r.End();
    return status;
}
FMOD_RESULT Call_Event_setCallback(Event *event, FMOD_EVENT_CALLBACK fn, void *user)
{
    Packet p(Event_setCallback,proxies.Id(event));
    p.U(fn ? p.id : 0);
    Selection previous{};
    {
        std::lock_guard<std::mutex> guard(reverse->lock);
        auto &entry = reverse->registered[p.id];
        previous = entry;
        if (fn) entry = {event, fn, user};
    }
    auto status = Simple(p);
    {
        std::lock_guard<std::mutex> guard(reverse->lock);
        if (status != FMOD_OK) reverse->registered[p.id] = previous;
        else if (!fn) reverse->registered.erase(p.id);
    }
    return status;
}
FMOD_RESULT Call_Event_setReverbProperties(Event *event, const FMOD_REVERB_CHANNELPROPERTIES *a)
{
    if (!a) return FMOD_ERR_INVALID_PARAM;
    Packet p(Event_setReverbProperties,proxies.Id(event));
    p.Put(a,ReverbFields);
    p.U(proxies.Id(a->ConnectionPoint));
    return Simple(p);
}

FMOD_RESULT Property(const Packet &p, void *value, bool text)
{
    if (!value) return FMOD_ERR_INVALID_PARAM;
    auto r = Request(p);
    auto result = Result(r);
    if (result == FMOD_OK) {
        if (text) {
            auto *name = proxies.Text(r);
            memcpy(value,&name,sizeof(name));
        } else r.Read(value,sizeof(Word));
    }
    r.End();
    return result;
}
FMOD_RESULT Call_EventGroup_getProperty(EventGroup *group, const char *name, void *value)
{
    if (!name) return FMOD_ERR_INVALID_PARAM;
    Packet p(EventGroup_getProperty,proxies.Id(group));
    p.Text(name);
    return Property(p,value,false);
}
FMOD_RESULT Call_Event_getProperty(Event *event, const char *name, void *value, bool instance)
{
    if (!name) return FMOD_ERR_INVALID_PARAM;
    Packet p(Event_getProperty,proxies.Id(event));
    p.Text(name); p.Flag(instance);
    return Property(p,value,TextProperty(name));
}
FMOD_RESULT Call_Event_getPropertyByIndex(Event *event, int index, void *value, bool instance)
{
    if (index < 0 || index >= FMOD_EVENTPROPERTY_USER_BASE) return FMOD_ERR_UNSUPPORTED;
    Packet p(Event_getPropertyByIndex,proxies.Id(event));
    p.I(index); p.Flag(instance);
    return Property(p,value,index == FMOD_EVENTPROPERTY_NAME);
}
FMOD_RESULT Call_Event_setPropertyByIndex(Event *event, int index, void *value, bool instance)
{
    if (!value) return FMOD_ERR_INVALID_PARAM;
    if (index <= FMOD_EVENTPROPERTY_NAME || index >= FMOD_EVENTPROPERTY_USER_BASE)
        return FMOD_ERR_UNSUPPORTED;
    Packet p(Event_setPropertyByIndex,proxies.Id(event));
    p.I(index); p.Put(value,sizeof(Word)); p.Flag(instance);
    return Simple(p);
}
} // namespace audio

#include "audio_client.inl"

namespace media
{
void StartCallbacks(Pair pipes)
{
    // The game keeps this DLL loaded for the process lifetime. The reader
    // owns its endpoints independently and finishes on worker EOF. No join
    // inside DllMain, which would block the Windows loader.
    std::thread([pair = std::move(pipes), state = audio::reverse]() mutable {
        audio::onCallbackThread = true;
        try {
            pair.Port().Serve([&](Packet &p, Packet &r) { state->Dispatch(p,r); });
        } catch (const std::exception &e) { OutputDebugStringA(e.what()); }
    }).detach();
}
} // namespace media

extern "C" FMOD_RESULT F_API FMOD_Memory_Initialize(void *pool, int length,
        FMOD_MEMORY_ALLOCCALLBACK, FMOD_MEMORY_REALLOCCALLBACK,
        FMOD_MEMORY_FREECALLBACK, FMOD_MEMORY_TYPE mask)
{
    if (pool || length) return FMOD_ERR_UNSUPPORTED;
    return audio::Guard([&] {
        wire::Packet p(audio::MemoryInit);
        p.U(mask);
        return audio::Simple(p);
    });
}
extern "C" FMOD_RESULT F_API FMOD_Memory_GetStats(int *used, int *peak)
{
    return audio::Guard([&] {
        auto r = audio::Request(wire::Packet(audio::MemoryStats));
        auto result = audio::Result(r);
        if (result == FMOD_OK) {
            int current = r.I(), max = r.I();
            if (used) *used = current;
            if (peak) *peak = max;
        }
        r.End();
        return result;
    });
}
extern "C" FMOD_RESULT F_API FMOD_EventSystem_Create(FMOD_EVENTSYSTEM **events)
{
    if (!events) return FMOD_ERR_INVALID_PARAM;
    *events = nullptr;
    return audio::Guard([&] {
        auto r = audio::Request(wire::Packet(audio::CreateSystem));
        auto result = audio::Result(r);
        if (result == FMOD_OK)
            *events = reinterpret_cast<FMOD_EVENTSYSTEM *>(audio::proxies.Get<FMOD::EventSystem>(r.U()));
        r.End();
        return result;
    });
}
