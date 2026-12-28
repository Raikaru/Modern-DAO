#pragma once

// Private, local, little-endian protocol for the two MSVC builds. Only
// fixed-width scalars, bounded arrays and object IDs cross the process boundary.
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "CSpeedTreeRT.h"
#include "CSpeedWind.h"
#include "GraphicsStructures/LeafLod.h"

namespace dao_tree
{
using Tree = CSpeedTreeRT;
using Geometry = Tree::SGeometry;
using Indexed = Geometry::IndexedGeometry;
using Billboard = Geometry::S360Billboard;
using Bank = Tree::SMapBank;
using Lod = Tree::SLodValues;
using Lighting = Tree::SLightShaderParams;
using GraphicsStructures::LeafLod;
using GraphicsStructures::LeafCard;
using GraphicsStructures::LeafMesh;
using Byte = unsigned char;
using Word = std::uint32_t;
static_assert(sizeof(float) == 4 && sizeof(int) == 4);
static_assert(sizeof(Lighting) == 32 && sizeof(Lod) == 36);
static_assert(std::is_trivially_copyable_v<Lighting> && std::is_trivially_copyable_v<Lod>);

enum class Request : Word {
    Hello = 1, NewTree, DropTree, LoadTree, Compute, Size, BranchLighting, LeafLighting,
    FrondLighting, BranchWind, LeafWind, FrondWind, LeafRocking, DeleteBranches,
    DeleteLeaves, DeleteFronds, DeleteTransient, TreeInfo, GeometryData, MapData,
    LodValues, ErrorText, MatrixCount, TextureFlip, BillboardDrop, SetCamera, Camera,
    BillboardLight, NewWind, DropWind, LoadWind, WindDirection, Gusting, Advance, WindData, LodBatch,
    Error = 0xffffffffu
};
constexpr Word MaxBytes = 64u * 1024 * 1024;
constexpr Word MaxText = 32768;
constexpr Word MaxMatrices = 1024;
constexpr Word MaxLevels = 256;
constexpr Word MaxCount = 4u * 1024 * 1024;
constexpr Word MaxMaps = 4096;
constexpr Word MaxCollisions = 65536;
constexpr Word MapLayers = 3; // Only diffuse, detail and normal are consumed by the game.
constexpr Word MaxQueries = 4096;
constexpr Word Protocol = 0x00010002;

inline void Require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

inline Word Count(Word n, Word limit = MaxCount)
{
    Require(n <= limit, "SpeedTree count exceeds limit");
    return n;
}

struct Packet
{
    std::vector<Byte> data;
    size_t pos = 0;

    void Write(const void *p, size_t n)
    {
        if (!n)
            return;
        Require(p && n <= MaxBytes - data.size(), "SpeedTree packet too large");
        auto bytes = static_cast<const Byte *>(p);
        data.insert(data.end(), bytes, bytes + n);
    }

    template<class T> void Put(const T &value)
    {
        static_assert(!std::is_pointer_v<T> && std::is_trivially_copyable_v<T>);
        Write(&value, sizeof(value));
    }

    void Flag(bool value) { Put(Word(value)); }

    void Text(const char *s)
    {
        Flag(s != nullptr);
        if (s) {
            const size_t length = strnlen(s, MaxText);
            Require(length < MaxText, "Unterminated SpeedTree string");
            Put(Word(length));
            Write(s, length);
        }
    }

    const Byte *Take(size_t n)
    {
        Require(n <= data.size() - pos, "Incomplete SpeedTree packet");
        pos += n;
        return n ? data.data() + pos - n : nullptr;
    }

    void Read(void *p, size_t n)
    {
        if (n) {
            Require(p != nullptr, "Missing SpeedTree destination");
            std::memcpy(p, Take(n), n);
        }
    }

    template<class T> T Get()
    {
        static_assert(!std::is_pointer_v<T> && std::is_trivially_copyable_v<T>);
        T value;
        Read(&value, sizeof(value));
        return value;
    }

    Word Number(Word limit = MaxCount) { return Count(Get<Word>(), limit); }
    bool Flag() { return Number(1) != 0; }

    std::string Text()
    {
        if (!Flag())
            return {};
        size_t size = Number(MaxText);
        return size ? std::string(reinterpret_cast<const char *>(Take(size)), size) : std::string();
    }

    void End() const { Require(pos == data.size(), "Unexpected SpeedTree payload"); }
};

// No compiler-specific padding or pointers in these records. The sizes are
// checked by the x86 worker and by the x64 consumer independently.
struct CameraState { float position[3], direction[3], azimuth, pitch; };
struct Frame { float normal[12], binormal[12], tangent[12]; };
struct Collision { int type; float position[3], dimensions[3], rotation[3]; };
struct TreeStats {
    float bounds[6];
    float materials[3][13];
    float lighting[8];
    float adjustment;
    int levels[3];
    int branchWind, branchLighting;
};
static_assert(sizeof(CameraState) == 32 && sizeof(Frame) == 144 && sizeof(Collision) == 40);
static_assert(sizeof(TreeStats) == 236);

#if defined(_WIN32)
class Handle
{
    HANDLE h = nullptr;
public:
    Handle() = default;
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    ~Handle() { Reset(); }
    void Reset(HANDLE next = nullptr)
    {
        if (h && h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        h = next;
    }
    HANDLE Get() const { return h; }
    HANDLE *Receive() { Reset(); return &h; }
};

inline void WriteAll(HANDLE h, const void *data, Word length)
{
    auto p = static_cast<const Byte *>(data);
    while (length) {
        DWORD done = 0;
        Require(WriteFile(h, p, length, &done, nullptr) && done, "SpeedTree pipe write failed");
        length -= done;
        p += done;
    }
}

inline bool ReadAll(HANDLE h, void *data, Word length, bool allowClose = false)
{
    auto p = static_cast<Byte *>(data);
    while (length) {
        DWORD done = 0;
        if (!ReadFile(h, p, length, &done, nullptr) || !done) {
            if (allowClose && p == data)
                return false;
            throw std::runtime_error("SpeedTree pipe closed during transfer");
        }
        length -= done;
        p += done;
    }
    return true;
}

struct Message
{
    Request op;
    Word object;
    Packet body;

    void Send(HANDLE pipe) const
    {
        Word length = Count(Word(body.data.size()), MaxBytes);
        const Word header[] = {Protocol, Word(op), object, length};
        WriteAll(pipe, header, sizeof(header));
        WriteAll(pipe, body.data.data(), length);
    }

    bool Receive(HANDLE pipe)
    {
        Word header[4];
        if (!ReadAll(pipe, header, sizeof(header), true))
            return false;
        Require(header[0] == Protocol, "Wrong SpeedTree worker protocol");
        op = Request(header[1]);
        object = header[2];
        body.pos = 0;
        body.data.resize(Count(header[3], MaxBytes));
        return ReadAll(pipe, body.data.data(), header[3]);
    }
};
#endif
} // namespace dao_tree
