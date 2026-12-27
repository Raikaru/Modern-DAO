#pragma once
#include "protocol.h"
#include "CSpeedTreeAllocator.h"
#include <new>

namespace dao_tree
{
// One owner per returned geometry channel or map bank. All returned pointers
// refer to native memory. Capture the allocator so changing the active
// allocator cannot change which heap releases an existing view.
class Arena
{
    CSpeedTreeAllocator *allocator;
    std::vector<void *> blocks;
    size_t used = 0;

    void *Allocate(size_t n)
    {
        Require(n && n <= MaxBytes * 2 - used, "SpeedTree view allocation limit");
        used += n;
        blocks.push_back(nullptr);
        void *p = allocator ? allocator->Allocate(unsigned(n), "DAO tree view") : ::operator new(n);
        if (!p)
            throw std::bad_alloc();
        blocks.back() = p;
        return p;
    }
public:
    explicit Arena(CSpeedTreeAllocator *a) : allocator(a) {}
    Arena(const Arena &) = delete;
    Arena &operator=(const Arena &) = delete;
    ~Arena()
    {
        for (void *p : blocks) {
            if (!p) continue;
            if (allocator) allocator->Free(p);
            else ::operator delete(p);
        }
    }

    template<class T> T *Array(Word n)
    {
        static_assert(std::is_trivially_destructible_v<T>);
        return n ? ::new (Allocate(size_t(n) * sizeof(T))) T[n]() : nullptr;
    }

    template<class T> T *Read(Packet &packet, Word n)
    {
        static_assert(std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>);
        const size_t size = size_t(n) * sizeof(T);
        const Byte *src = packet.Take(size);
        T *dest = Array<T>(n);
        if (size)
            std::memcpy(dest, src, size);
        return dest;
    }

    template<class T> T *Optional(Packet &packet, Word n)
    {
        return packet.Flag() ? Read<T>(packet, n) : nullptr;
    }

    char *Text(Packet &packet)
    {
        if (!packet.Flag())
            return nullptr;
        Word n = packet.Number(MaxText);
        char *s = Array<char>(n + 1);
        packet.Read(s, n);
        return s;
    }
};

inline Indexed ReadIndexed(Packet &in, Arena &arena)
{
    Indexed g{};
    const Word n = g.vertexCount = in.Number();
    const Word levels = g.unk00 = in.Number(MaxLevels);
    auto *counts = arena.Array<int>(levels);
    auto *lengths = arena.Array<const int *>(levels);
    auto *strips = arena.Array<const void *const *>(levels);
    g.stripCounts = counts;
    g.stripLengths = lengths;
    g.strips = strips;
    for (Word i = 0; i < levels; ++i) {
        Word count = in.Number();
        counts[i] = int(count);
        int *sizes = arena.Array<int>(count);
        auto **list = arena.Array<const void *>(count);
        lengths[i] = sizes;
        strips[i] = list;
        for (Word j = 0; j < count; ++j) {
            Word length = in.Number();
            sizes[j] = int(length);
            list[j] = arena.Read<Word>(in, length);
        }
    }
    g.colors = arena.Optional<unsigned>(in, n);
    g.normals = arena.Optional<float>(in, n * 3);
    g.binormals = arena.Optional<float>(in, n * 3);
    g.tangents = arena.Optional<float>(in, n * 3);
    g.positions = arena.Optional<float>(in, n * 3);
    for (auto &v : g.windWeights) v = arena.Optional<float>(in, n);
    for (auto &v : g.windMatrixIndices) v = arena.Optional<Byte>(in, n);
    for (auto &v : g.texCoords) v = arena.Optional<float>(in, n * 2);
    return g;
}

inline void ReadCard(Packet &in, Arena &arena, LeafCard &card)
{
    card.width = in.Get<float>();
    card.height = in.Get<float>();
    card.pivotX = in.Get<float>();
    card.pivotY = in.Get<float>();
    card.angleX = in.Get<float>();
    card.angleY = in.Get<float>();
    card.texCoords = arena.Optional<float[2]>(in, 4);
    if (!in.Flag())
        return;
    auto *mesh = arena.Array<LeafMesh>(1);
    card.mesh = mesh;
    Word n = mesh->vertexCount = in.Number();
    mesh->indexCount = int(in.Number());
    mesh->positions = arena.Optional<float[3]>(in, n);
    mesh->texCoords = arena.Optional<float[2]>(in, n);
    mesh->normals = arena.Optional<float[3]>(in, n);
    mesh->indices = arena.Optional<int>(in, mesh->indexCount);
}

inline LeafLod *ReadLeaves(Packet &in, Arena &arena, Word levels)
{
    auto *lods = arena.Array<LeafLod>(levels);
    for (Word i = 0; i < levels; ++i) {
        auto &l = lods[i];
        const Word count = in.Number();
        l.numLeaves = int(count);
        l.leafRockScalar = in.Get<float>();
        l.leafRustleScalar = in.Get<float>();
        if (!count)
            continue;
        l.cardIndices = arena.Read<Byte>(in, count);
        l.centerCoords = arena.Optional<float>(in, count * 3);
        l.windWeights = arena.Optional<float>(in, count);
        l.cornerNormals = arena.Optional<float>(in, count * 12);
        l.binormals = arena.Optional<float>(in, count * 12);
        l.tangents = arena.Optional<float>(in, count * 12);
        for (auto &w : l.windMatrixWeights) w = arena.Optional<float>(in, count);
        for (auto &ind : l.windMatrixIndices) ind = arena.Optional<Byte>(in, count);
        const Word size = 1u + *std::max_element(l.cardIndices, l.cardIndices + count);
        auto *cards = arena.Array<LeafCard>(size);
        l.cards = cards;
        bool seen[256]{};
        for (Word j = 0; j < count; ++j) {
            Byte index = l.cardIndices[j];
            if (!seen[index]) {
                ReadCard(in, arena, cards[index]);
                seen[index] = true;
            }
        }
    }
    return lods;
}

struct GeometryViews
{
    // Each geometry bit may be refreshed separately by GetGeometry.
    std::array<std::unique_ptr<Arena>, 4> owners;
    void Update(Packet &in, Geometry &geom, Word mask, CSpeedTreeAllocator *allocator)
    {
        for (int i = 0; i < 4; ++i) {
            if (!(mask & (1u << i)))
                continue;
            auto view = std::make_unique<Arena>(allocator);
            if (i < 2) {
                geom.indexed[i] = ReadIndexed(in, *view);
            } else if (i == 2) {
                Word levels = in.Number(MaxLevels);
                geom.leafLods = ReadLeaves(in, *view, levels);
                geom.unkC0 = levels;
            } else {
                geom.billboardWidth = in.Get<float>();
                geom.billboardHeight = in.Get<float>();
                geom.billboardScale = in.Get<float>();
                geom.billboardCount = in.Number(MaxMaps);
                geom.billboardData = view->Optional<float>(in, geom.billboardCount * 8);
            }
            owners[i] = std::move(view);
        }
        in.End();
    }
};

inline const char **ReadMaps(Packet &in, Arena &arena)
{
    if (!in.Flag()) return nullptr;
    auto **paths = arena.Array<const char *>(MapLayers);
    for (Word i = 0; i < MapLayers; ++i)
        paths[i] = arena.Text(in);
    return paths;
}

inline const char ***ReadMapSets(Packet &in, Arena &arena, Word &count)
{
    count = in.Number(MaxMaps);
    auto ***sets = arena.Array<const char **>(count);
    for (Word i = 0; i < count; ++i)
        sets[i] = ReadMaps(in, arena);
    return sets;
}

inline void ReadBank(Packet &in, Arena &arena, Bank &bank)
{
    bank.branchMaps = ReadMaps(in, arena);
    bank.leafMaps = ReadMapSets(in, arena, bank.leafMapCount);
    bank.frondMaps = ReadMapSets(in, arena, bank.unk0C);
    bank.compositeMaps = ReadMaps(in, arena);
    bank.billboardMaps = ReadMaps(in, arena);
    bank.shadow = arena.Text(in);
    in.End();
}
} // namespace dao_tree
