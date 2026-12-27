// Win32 FMOD Ex / Event implementation. This is the only process holding
// FMOD pointers or the DirectSound device used for movie sound.
#include "audio.h"

namespace audio
{
class Handles
{
    // Types have distinct identity even if two FMOD interfaces share an address.
    template<class T> static const void *Tag() { static Byte tag; return &tag; }
    using Key = std::pair<const void *, void *>;
    std::map<Key, Word> ids;
    std::map<Word, Key> objects;
    Word next = 1;
public:
    template<class T> Word Id(T *p)
    {
        if (!p) return 0;
        Key key{Tag<T>(), p};
        auto [it, add] = ids.emplace(key, next);
        if (add) {
            Check(next != 0, "Too many FMOD handles");
            objects.emplace(next++, key);
        }
        return it->second;
    }
    template<class T> T *Get(Word id)
    {
        if (!id) return nullptr;
        auto key = objects.at(id);
        Check(key.first == Tag<T>(), "FMOD object type mismatch");
        return static_cast<T *>(key.second);
    }
};
Handles handles;
void *directSoundDevice = nullptr;
Stream callbacks{};
std::mutex callbackLock;

void ResetWorker()
{
    directSoundDevice = nullptr;
    handles = {};
}

template<class F> FMOD_RESULT Callback(F fn) noexcept
{
    try {
        std::lock_guard<std::mutex> hold(callbackLock);
        return fn();
    } catch (...) { return FMOD_ERR_INTERNAL; }
}

struct File { Word id; };
FMOD_RESULT F_CALLBACK OpenFile(const char *name, int unicode, unsigned *size, void **handle, void **user)
{
    return Callback([&] {
        if (!name || !size || !handle) return FMOD_ERR_INVALID_PARAM;
        Packet p(FileOpen);
        p.I(unicode);
        if (unicode) {
            auto *wide = reinterpret_cast<const wchar_t *>(name);
            Word n = Count(wcsnlen(wide, MaxString + 1), MaxString);
            p.Blob(wide, sizeof(wchar_t) * (n + 1));
        } else {
            p.Text(name);
        }
        auto file = std::make_unique<File>();
        auto result = callbacks.Call(p);
        auto status = Result(result);
        if (status == FMOD_OK) {
            *size = result.U();
            file->id = result.U();
            if (user) *user = file.get();
            *handle = file.release();
        }
        result.End();
        return status;
    });
}
FMOD_RESULT F_CALLBACK CloseFile(void *ptr, void *)
{
    return Callback([&] {
        std::unique_ptr<File> file(static_cast<File *>(ptr));
        if (!file) return FMOD_ERR_INVALID_PARAM;
        auto reply = callbacks.Call(Packet(FileClose, file->id));
        return Result(reply);
    });
}
FMOD_RESULT F_CALLBACK ReadFileData(void *ptr, void *buffer, unsigned bytes, unsigned *n, void *)
{
    return Callback([&] {
        if (!ptr || !n || (bytes && !buffer)) return FMOD_ERR_INVALID_PARAM;
        *n = 0;
        while (*n < bytes) {
            Packet p(FileRead, static_cast<File *>(ptr)->id);
            auto requested = (std::min)(bytes - *n, ReadChunk);
            p.U(requested);
            auto result = callbacks.Call(p);
            auto status = Result(result);
            auto amount = result.Size(requested);
            result.Read(static_cast<Byte *>(buffer) + *n, amount);
            result.End();
            *n += amount;
            if (status != FMOD_OK || amount != requested) return status;
        }
        return FMOD_OK;
    });
}
FMOD_RESULT F_CALLBACK SeekFile(void *ptr, unsigned position, void *)
{
    return Callback([&] {
        if (!ptr) return FMOD_ERR_INVALID_PARAM;
        Packet p(FileSeek, static_cast<File *>(ptr)->id);
        p.U(position);
        auto result = callbacks.Call(p);
        return Result(result);
    });
}
FMOD_RESULT F_CALLBACK EventCallback(FMOD_EVENT *, FMOD_EVENT_CALLBACKTYPE type,
                                     void *arg1, void *arg2, void *token)
{
    // This is the only callback consumed by CContent_FMOD. Other FMOD
    // notifications can contain private engine pointers and are ignored.
    if (type != FMOD_EVENT_CALLBACKTYPE_SOUNDDEF_SELECTINDEX) return FMOD_OK;
    return Callback([&] {
        if (!arg2 || !token) return FMOD_ERR_INVALID_PARAM;
        Packet p(SelectSound, static_cast<Word>(reinterpret_cast<UINT_PTR>(token)));
        WriteString(p, static_cast<const char *>(arg1));
        p.I(*static_cast<int *>(arg2));
        auto result = callbacks.Call(p);
        auto status = Result(result);
        if (status == FMOD_OK) *static_cast<int *>(arg2) = result.I();
        result.End();
        return status;
    });
}

void Reply_System_setFileSystem(Packet &p, Packet &r)
{
    auto *sys = handles.Get<System>(p.id);
    bool use = p.Flag();
    r.Store(sys->setFileSystem(use ? OpenFile : nullptr, use ? CloseFile : nullptr,
                               use ? ReadFileData : nullptr, use ? SeekFile : nullptr, p.I()));
}
void Reply_System_setAdvancedSettings(Packet &p, Packet &r)
{
    auto settings = DecodeAdvanced(p);
    r.Store(handles.Get<System>(p.id)->setAdvancedSettings(&settings));
}
void Reply_System_getOutputHandle(Packet &p, Packet &r)
{
    auto status = handles.Get<System>(p.id)->getOutputHandle(&directSoundDevice);
    r.Store(status);
    if (status == FMOD_OK) r.Flag(directSoundDevice != nullptr);
}
void Reply_EventSystem_init(Packet &p, Packet &r)
{
    auto *sys = handles.Get<EventSystem>(p.id);
    int n = p.I();
    auto flags = p.U();
    // DirectSound accepts a cross-process HWND, never a game memory pointer.
    HWND window = static_cast<HWND>(ULongToHandle(p.U()));
    r.Store(sys->init(n, flags, window, p.U()));
}
void Reply_EventSystem_getInfo(Packet &p, Packet &r)
{
    FMOD_EVENT_SYSTEMINFO info{};
    std::vector<FMOD_EVENT_WAVEBANKINFO> banks(p.Size(MaxBanks));
    info.maxwavebanks = int(banks.size());
    info.wavebankinfo = banks.empty() ? nullptr : banks.data();
    auto status = handles.Get<EventSystem>(p.id)->getInfo(&info);
    r.Store(status);
    if (status == FMOD_OK) {
        r.I(info.numevents); r.I(info.numinstances); r.I(info.numplayingevents);
        SendBanks(r, info, banks.size());
    }
}
void Reply_Event_getInfo(Packet &p, Packet &r)
{
    bool wantIndex = p.Flag(), wantName = p.Flag(), wantInfo = p.Flag();
    int index = 0;
    char *name = nullptr;
    FMOD_EVENT_INFO info{};
    std::vector<FMOD_EVENT_WAVEBANKINFO> banks(p.Size(MaxBanks));
    info.maxwavebanks = int(banks.size());
    info.wavebankinfo = banks.empty() ? nullptr : banks.data();
    auto status = handles.Get<Event>(p.id)->getInfo(wantIndex ? &index : nullptr,
            wantName ? &name : nullptr, wantInfo ? &info : nullptr);
    r.Store(status);
    if (status != FMOD_OK) return;
    if (wantIndex) r.I(index);
    if (wantName) WriteString(r, name);
    if (wantInfo) {
        r.I(info.memoryused); r.I(info.positionms); r.I(info.lengthms); r.I(info.channelsplaying);
        r.I(info.instancesactive); r.U(info.projectid); r.U(info.systemid);
        r.F(info.audibility); r.I(info.numinstances);
        WriteValue(r, info.guid);
        SendBanks(r, info, banks.size());
    }
}
void Reply_Event_setCallback(Packet &p, Packet &r)
{
    Word cookie = p.U();
    r.Store(handles.Get<Event>(p.id)->setCallback(cookie ? EventCallback : nullptr, ULongToPtr(cookie)));
}
void Reply_Event_setReverbProperties(Packet &p, Packet &r)
{
    FMOD_REVERB_CHANNELPROPERTIES props{};
    p.Read(&props, ReverbFields);
    props.ConnectionPoint = reinterpret_cast<FMOD_DSP *>(handles.Get<DSP>(p.U()));
    r.Store(handles.Get<Event>(p.id)->setReverbProperties(&props));
}
void Reply_EventGroup_getProperty(Packet &p, Packet &r)
{
    auto name = p.Text();
    Word value = 0; // DAO's group properties are integers.
    auto result = handles.Get<EventGroup>(p.id)->getProperty(name.c_str(), &value);
    r.Store(result);
    if (result == FMOD_OK) r.U(value);
}
void Reply_Event_getProperty(Packet &p, Packet &r)
{
    auto name = p.Text();
    Word value = 0;
    const char *string = nullptr;
    bool text = TextProperty(name.c_str());
    void *data = text ? static_cast<void *>(&string) : static_cast<void *>(&value);
    auto result = handles.Get<Event>(p.id)->getProperty(name.c_str(), data, p.Flag());
    r.Store(result);
    if (result == FMOD_OK) {
        if (text) WriteString(r, string);
        else r.U(value);
    }
}
void Reply_Event_getPropertyByIndex(Packet &p, Packet &r)
{
    int index = p.I();
    Word value = 0;
    const char *name = nullptr;
    bool text = index == FMOD_EVENTPROPERTY_NAME;
    void *data = text ? static_cast<void *>(&name) : static_cast<void *>(&value);
    auto result = handles.Get<Event>(p.id)->getPropertyByIndex(index, data, p.Flag());
    r.Store(result);
    if (result == FMOD_OK) {
        if (text) WriteString(r, name);
        else r.U(value);
    }
}
void Reply_Event_setPropertyByIndex(Packet &p, Packet &r)
{
    int index = p.I();
    Word value = p.U();
    r.Store(handles.Get<Event>(p.id)->setPropertyByIndex(index, &value, p.Flag()));
}

void Process(Packet &tx, Packet &rx)
{
    switch (tx.op) {
    case CreateSystem: {
        EventSystem *sys = nullptr;
        auto result = FMOD::EventSystem_Create(&sys);
        rx.Store(result);
        if (result == FMOD_OK) rx.U(handles.Id(sys));
        return;
    }
    case MemoryInit:
        // The x86 DLL must allocate in its own address space. Leave its
        // allocator at the SDK default and keep the requested memory mask.
        rx.Store(FMOD_Memory_Initialize(nullptr,0,nullptr,nullptr,nullptr,tx.U()));
        return;
    case MemoryStats: {
        int used = 0, max = 0;
        auto result = FMOD_Memory_GetStats(&used,&max);
        rx.Store(result);
        if (result == FMOD_OK) { rx.I(used); rx.I(max); }
        return;
    }
#include "audio_worker.inl"
    default: throw std::runtime_error("Unexpected FMOD request");
    }
}
} // namespace audio

namespace media
{
void ConnectAudio(Stream pipes) { audio::callbacks = pipes; }
void *Device() { return audio::directSoundDevice; }
void ProcessAudio(Packet &p, Packet &out) { audio::Process(p, out); }
} // namespace media
