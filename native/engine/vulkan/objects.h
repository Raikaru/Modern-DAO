#pragma once

#include "render.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace dao::gfx::game {

// This is an in-process binding for the game's existing draw API. None
// of the objects wrap a Windows device, swap chain or graphics runtime.
struct Context {
    Context(IDirect3DDevice9 *owner, unsigned w, unsigned h, SDL_Window *window, bool vsync)
        : device(owner), gpu(w, h, window, vsync) {}
    IDirect3DDevice9 *device;
    Campaign gpu;
    std::recursive_mutex lock;
};
using Shared = std::shared_ptr<Context>;

template<class F>
HRESULT attempt(const char *operation, F &&function)
{
    try {
        function();
        return D3D_OK;
    } catch (const std::bad_alloc &) {
        return E_OUTOFMEMORY;
    } catch (const std::exception &e) {
        static std::atomic<unsigned> errors{};
        if (errors++ < 8) std::fprintf(stderr, "dao-vk %s: %s\n", operation, e.what());
        return D3DERR_INVALIDCALL;
    }
}

template<class Interface, class Object, class... Args>
HRESULT create(Interface **out, Args &&...args)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out = nullptr;
    return attempt("create", [&] { *out = new Object(std::forward<Args>(args)...); });
}

template<class T>
HRESULT acquire(T *object, T **out)
{
    if (!out) return D3DERR_INVALIDCALL;
    *out = object;
    if (object) object->AddRef();
    return D3D_OK;
}

template<class T>
class Ref {
    T *value = nullptr;
public:
    Ref() = default;
    Ref(const Ref &) = delete;
    Ref &operator=(const Ref &) = delete;
    ~Ref() { if (value) value->Release(); }
    void bind(T *obj) {
        if (obj == value) return;
        if (obj) obj->AddRef();
        attach(obj);
    }
    void attach(T *obj) {
        auto *old = std::exchange(value, obj);
        if (old) old->Release();
    }
    T *get() const { return value; }
    HRESULT copy(T **out) const { return acquire(value, out); }
};

template<class Interface, const GUID &id>
class Object : public Interface {
    std::atomic<ULONG> refs{1}, owners{1};
public:
    virtual ~Object() = default;
    HRESULT QueryInterface(REFIID iid, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != id &&
            !(std::is_base_of_v<IDirect3DResource9, Interface> && iid == IID_IDirect3DResource9) &&
            !(std::is_base_of_v<IDirect3DBaseTexture9, Interface> && iid == IID_IDirect3DBaseTexture9))
            return E_NOINTERFACE;
        *out = static_cast<Interface *>(this);
        AddRef();
        return D3D_OK;
    }
    // A bound program stays alive after the engine releases its last
    // public reference. The engine drains Release() down to zero at shutdown.
    void retain() { ++owners; }
    void drop() { if (!--owners) delete this; }
    ULONG AddRef() override { retain(); return ++refs; }
    ULONG Release() override {
        const auto n = --refs;
        drop();
        return n;
    }
};

template<class Interface, const GUID &id>
class Child : public Object<Interface, id> {
protected:
    Shared context;
public:
    explicit Child(Shared c) : context(std::move(c)) {}
    HRESULT GetDevice(IDirect3DDevice9 **out) override { return acquire(context->device, out); }
};

template<class Interface, const GUID &id>
class Data : public Child<Interface, id> {
public:
    using Child<Interface, id>::Child;
    HRESULT SetPrivateData(REFGUID, const void *, DWORD, DWORD) override { return E_NOTIMPL; }
    HRESULT GetPrivateData(REFGUID, void *, DWORD *) override { return D3DERR_NOTFOUND; }
    HRESULT FreePrivateData(REFGUID) override { return D3DERR_NOTFOUND; }
};

template<class Interface, const GUID &id, D3DRESOURCETYPE type>
class Resource : public Data<Interface, id> {
    DWORD priority = 0;
public:
    using Data<Interface, id>::Data;
    DWORD SetPriority(DWORD p) override { return std::exchange(priority, p); }
    DWORD GetPriority() override { return priority; }
    void PreLoad() override {}
    D3DRESOURCETYPE GetType() override { return type; }
};

template<class Interface, const GUID &id, D3DRESOURCETYPE type, class Desc>
class Buffer final : public Resource<Interface, id, type> {
    Desc desc;
public:
    MeshBuffer storage;
    Buffer(Shared c, Desc d) : Resource<Interface, id, type>(c), desc(d), storage(d.Size, d.Usage) {}
    HRESULT GetDesc(Desc *out) override {
        if (!out) return D3DERR_INVALIDCALL;
        *out = desc;
        return D3D_OK;
    }
    HRESULT Lock(UINT offset, UINT size, void **out, DWORD flags) override {
        if (!out || storage.locked || offset > storage.bytes.size() || size > storage.bytes.size() - offset)
            return D3DERR_INVALIDCALL;
        storage.locked = true;
        if (!(flags & D3DLOCK_READONLY)) storage.resident.reset();
        *out = storage.bytes.data() + offset;
        return D3D_OK;
    }
    HRESULT Unlock() override {
        return std::exchange(storage.locked, false) ? D3D_OK : D3DERR_INVALIDCALL;
    }
};
using Vertices = Buffer<IDirect3DVertexBuffer9, IID_IDirect3DVertexBuffer9, D3DRTYPE_VERTEXBUFFER, D3DVERTEXBUFFER_DESC>;
using Indices = Buffer<IDirect3DIndexBuffer9, IID_IDirect3DIndexBuffer9, D3DRTYPE_INDEXBUFFER, D3DINDEXBUFFER_DESC>;

class Layout final : public Child<IDirect3DVertexDeclaration9, IID_IDirect3DVertexDeclaration9> {
public:
    State::Elements elements;
    Layout(Shared c, const D3DVERTEXELEMENT9 *input) : Child(c) {
        if (input) for (unsigned i = 0; i <= MAXD3DDECLLENGTH; ++i) {
            elements.push_back(input[i]);
            if (input[i].Stream == 0xff) return;
            if (input[i].Stream >= 16 || input[i].Type >= D3DDECLTYPE_UNUSED) break;
        }
        throw std::runtime_error("Invalid vertex declaration");
    }
    HRESULT GetDeclaration(D3DVERTEXELEMENT9 *out, UINT *count) override {
        if (!count || (out && *count < elements.size())) return D3DERR_INVALIDCALL;
        *count = elements.size();
        if (out) std::copy(elements.begin(), elements.end(), out);
        return D3D_OK;
    }
};

template<class Interface, const GUID &id, bool vertex>
class Shader final : public Child<Interface, id> {
public:
    Program program;
    Shader(Shared c, const DWORD *tokens) : Child<Interface, id>(c), program(reinterpret_cast<const std::uint32_t *>(tokens), 65536) {
        if (program.vertex != vertex) throw std::runtime_error("Wrong shader stage");
    }
    HRESULT GetFunction(void *out, UINT *size) override {
        UINT bytes = program.code.size() * sizeof(DWORD);
        if (!size || (out && *size < bytes)) return D3DERR_INVALIDCALL;
        *size = bytes;
        if (out) std::memcpy(out, program.code.data(), bytes);
        return D3D_OK;
    }
};
using Vertex = Shader<IDirect3DVertexShader9, IID_IDirect3DVertexShader9, true>;
using Fragment = Shader<IDirect3DPixelShader9, IID_IDirect3DPixelShader9, false>;

template<class Interface, class ProgramType>
class BoundProgram {
    ProgramType *value = nullptr;
public:
    BoundProgram() = default;
    BoundProgram(const BoundProgram &) = delete;
    BoundProgram &operator=(const BoundProgram &) = delete;
    ~BoundProgram() { if (value) value->drop(); }
    void bind(Interface *shader) {
        auto *next = static_cast<ProgramType *>(shader);
        if (next == value) return;
        if (next) next->retain();
        auto *old = std::exchange(value, next);
        if (old) old->drop();
    }
    HRESULT copy(Interface **out) const { return acquire<Interface>(value, out); }
};

using Storage = std::shared_ptr<Texture>;
HRESULT describe(View view, D3DSURFACE_DESC *desc);
HRESULT describe(View view, D3DVOLUME_DESC *desc);
HRESULT lockRect(Context &c, View view, D3DLOCKED_RECT *out, const RECT *rect, DWORD flags);
HRESULT lockBox(Context &c, View view, D3DLOCKED_BOX *out, const D3DBOX *box, DWORD flags);
HRESULT unlock(View view);

class Surface final : public Resource<IDirect3DSurface9, IID_IDirect3DSurface9, D3DRTYPE_SURFACE> {
    Storage storage;
    unsigned level, layer;
    Ref<IUnknown> parent;
public:
    Surface(Shared c, Storage t, unsigned l = 0, unsigned face = 0, IUnknown *owner = nullptr)
        : Resource(c), storage(std::move(t)), level(l), layer(face) { parent.bind(owner); }
    View view() const { return {storage.get(), level, layer}; }
    HRESULT GetContainer(REFIID iid, void **out) override {
        auto *owner = parent.get() ? parent.get() : context->device;
        return owner ? owner->QueryInterface(iid, out) : E_NOINTERFACE;
    }
    HRESULT GetDesc(D3DSURFACE_DESC *out) override { return describe(view(), out); }
    HRESULT LockRect(D3DLOCKED_RECT *out, const RECT *r, DWORD f) override { return lockRect(*context, view(), out, r, f); }
    HRESULT UnlockRect() override { return unlock(view()); }
    HRESULT GetDC(HDC *) override { return D3DERR_INVALIDCALL; }
    HRESULT ReleaseDC(HDC) override { return D3DERR_INVALIDCALL; }
};
inline View surface(IDirect3DSurface9 *s) { return s ? static_cast<Surface *>(s)->view() : View{}; }

class Volume final : public Data<IDirect3DVolume9, IID_IDirect3DVolume9> {
    Storage storage;
    unsigned level;
    Ref<IUnknown> parent;
    View view() const { return {storage.get(), level}; }
public:
    Volume(Shared c, Storage t, unsigned l, IUnknown *owner) : Data(c), storage(std::move(t)), level(l) { parent.bind(owner); }
    HRESULT GetContainer(REFIID iid, void **out) override { return parent.get()->QueryInterface(iid, out); }
    HRESULT GetDesc(D3DVOLUME_DESC *out) override { return describe(view(), out); }
    HRESULT LockBox(D3DLOCKED_BOX *out, const D3DBOX *box, DWORD f) override { return lockBox(*context, view(), out, box, f); }
    HRESULT UnlockBox() override { return unlock(view()); }
};

template<class Interface, const GUID &id, D3DRESOURCETYPE type, class Desc>
class Sampled : public Resource<Interface, id, type> {
    D3DTEXTUREFILTERTYPE filter = D3DTEXF_LINEAR;
protected:
    View view(UINT level, UINT face = 0) {
        return level < storage->levels && face < storage->layers ? View{storage.get(), level, face} : View{};
    }
public:
    Storage storage;
    Sampled(Shared c, Storage t) : Resource<Interface, id, type>(c), storage(std::move(t)) {}
    DWORD SetLOD(DWORD lod) override { return std::exchange(storage->lod, std::min<DWORD>(lod, storage->levels - 1)); }
    DWORD GetLOD() override { return storage->lod; }
    DWORD GetLevelCount() override { return storage->usage & D3DUSAGE_AUTOGENMIPMAP ? 1 : storage->levels; }
    HRESULT SetAutoGenFilterType(D3DTEXTUREFILTERTYPE t) override { filter = t; return D3D_OK; }
    D3DTEXTUREFILTERTYPE GetAutoGenFilterType() override { return filter; }
    void GenerateMipSubLevels() override {
        std::lock_guard guard(this->context->lock);
        attempt("mipmap", [&] { this->context->gpu.generate(*storage); });
    }
    HRESULT GetLevelDesc(UINT l, Desc *out) override { return describe(view(l), out); }
};

class Image final : public Sampled<IDirect3DTexture9, IID_IDirect3DTexture9, D3DRTYPE_TEXTURE, D3DSURFACE_DESC> {
public:
    using Sampled::Sampled;
    HRESULT GetSurfaceLevel(UINT l, IDirect3DSurface9 **out) override {
        if (!view(l)) return D3DERR_INVALIDCALL;
        return create<IDirect3DSurface9, Surface>(out, context, storage, l, 0, this);
    }
    HRESULT LockRect(UINT l, D3DLOCKED_RECT *out, const RECT *r, DWORD f) override {
        return lockRect(*context, view(l), out, r, f);
    }
    HRESULT UnlockRect(UINT l) override { return unlock(view(l)); }
    HRESULT AddDirtyRect(const RECT *) override { return D3D_OK; }
};

class Cube final : public Sampled<IDirect3DCubeTexture9, IID_IDirect3DCubeTexture9, D3DRTYPE_CUBETEXTURE, D3DSURFACE_DESC> {
public:
    using Sampled::Sampled;
    HRESULT GetCubeMapSurface(D3DCUBEMAP_FACES face, UINT l, IDirect3DSurface9 **out) override {
        if (!view(l, face)) return D3DERR_INVALIDCALL;
        return create<IDirect3DSurface9, Surface>(out, context, storage, l, unsigned(face), this);
    }
    HRESULT LockRect(D3DCUBEMAP_FACES face, UINT l, D3DLOCKED_RECT *out, const RECT *r, DWORD f) override {
        return lockRect(*context, view(l, face), out, r, f);
    }
    HRESULT UnlockRect(D3DCUBEMAP_FACES face, UINT l) override { return unlock(view(l, face)); }
    HRESULT AddDirtyRect(D3DCUBEMAP_FACES, const RECT *) override { return D3D_OK; }
};

class Image3D final : public Sampled<IDirect3DVolumeTexture9, IID_IDirect3DVolumeTexture9, D3DRTYPE_VOLUMETEXTURE, D3DVOLUME_DESC> {
public:
    using Sampled::Sampled;
    HRESULT GetVolumeLevel(UINT l, IDirect3DVolume9 **out) override {
        if (!view(l)) return D3DERR_INVALIDCALL;
        return create<IDirect3DVolume9, Volume>(out, context, storage, l, this);
    }
    HRESULT LockBox(UINT l, D3DLOCKED_BOX *out, const D3DBOX *b, DWORD f) override {
        return lockBox(*context, view(l), out, b, f);
    }
    HRESULT UnlockBox(UINT l) override { return unlock(view(l)); }
    HRESULT AddDirtyBox(const D3DBOX *) override { return D3D_OK; }
};

inline Texture *texture(IDirect3DBaseTexture9 *t)
{
    if (!t) return nullptr;
    switch (t->GetType()) {
    case D3DRTYPE_TEXTURE: return static_cast<Image *>(t)->storage.get();
    case D3DRTYPE_CUBETEXTURE: return static_cast<Cube *>(t)->storage.get();
    case D3DRTYPE_VOLUMETEXTURE: return static_cast<Image3D *>(t)->storage.get();
    default: return nullptr;
    }
}

} // namespace dao::gfx::game
