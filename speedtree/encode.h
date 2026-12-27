#pragma once
#include "runtime32.h"

namespace dao_tree
{
// Copy the arrays consumed by SpeedTreeForest. An absent channel must stay
// absent so the renderer picks the same vertex declaration.
template<class T>
void WriteArray(Packet &out, const T *src, Word count)
{
    static_assert(!std::is_pointer_v<T>);
    out.Flag(count && src);
    if (count && src) {
        Require(count <= MaxBytes / sizeof(T), "SpeedTree array exceeds packet");
        out.Write(src, count * sizeof(T));
    }
}

inline void WriteIndexed(Packet &out, const Indexed &g)
{
    const Word n = Count(g.vertexCount);
    const Word lods = Count(g.unk00, MaxLevels);
    out.Put(n);
    out.Put(lods);
    Require(!lods || g.stripCounts, "Missing strip counts");
    for (Word i = 0; i < lods; ++i) {
        const Word strips = Count(g.stripCounts[i]);
        out.Put(strips);
        for (Word j = 0; j < strips; ++j) {
            Require(g.stripLengths && g.stripLengths[i], "Missing strip length");
            const Word length = Count(g.stripLengths[i][j]);
            out.Put(length);
            if (length) {
                Require(g.strips && g.strips[i] && g.strips[i][j], "Missing strip indices");
                out.Write(g.strips[i][j], length * 4);
            }
        }
    }
    WriteArray(out, g.colors, n);
    WriteArray(out, g.normals, n * 3);
    WriteArray(out, g.binormals, n * 3);
    WriteArray(out, g.tangents, n * 3);
    WriteArray(out, g.positions, n * 3);
    for (auto *weights : g.windWeights)
        WriteArray(out, weights, n);
    for (auto *indices : g.windMatrixIndices)
        WriteArray(out, indices, n);
    for (auto *uv : g.texCoords)
        WriteArray(out, uv, n * 2);
}

inline void WriteCard(Packet &out, const LeafCard &card)
{
    out.Put(card.width);
    out.Put(card.height);
    out.Put(card.pivotX);
    out.Put(card.pivotY);
    out.Put(card.angleX);
    out.Put(card.angleY);
    WriteArray(out, card.texCoords, 4);
    out.Flag(card.mesh != nullptr);
    if (card.mesh) {
        auto &m = *card.mesh;
        const Word n = Count(m.vertexCount);
        const Word length = Count(m.indexCount);
        out.Put(n);
        out.Put(length);
        WriteArray(out, m.positions, n);
        WriteArray(out, m.texCoords, n);
        WriteArray(out, m.normals, n);
        WriteArray(out, m.indices, length);
    }
}

inline void WriteLeaves(Packet &out, const Geometry &geometry)
{
    const Word levels = Count(geometry.unkC0, MaxLevels);
    out.Put(levels);
    Require(!levels || geometry.leafLods, "Missing leaf levels");
    for (Word i = 0; i < levels; ++i) {
        auto &l = geometry.leafLods[i];
        const Word count = Count(l.numLeaves);
        out.Put(count);
        out.Put(l.leafRockScalar);
        out.Put(l.leafRustleScalar);
        if (!count)
            continue;
        Require(l.cardIndices && l.cards, "Missing leaf card table");
        out.Write(l.cardIndices, count);
        WriteArray(out, l.centerCoords, count * 3);
        WriteArray(out, l.windWeights, count);
        WriteArray(out, l.cornerNormals, count * 12);
        WriteArray(out, l.binormals, count * 12);
        WriteArray(out, l.tangents, count * 12);
        for (auto *w : l.windMatrixWeights)
            WriteArray(out, w, count);
        for (auto *ind : l.windMatrixIndices)
            WriteArray(out, ind, count);

        // The SDK does not expose the table size in the game ABI. Emit
        // each referenced byte index once and preserve sparsity.
        bool seen[256]{};
        for (Word j = 0; j < count; ++j) {
            Byte index = l.cardIndices[j];
            if (!seen[index]) {
                WriteCard(out, l.cards[index]);
                seen[index] = true;
            }
        }
    }
}

inline void WriteGeometry(Packet &out, Tree &tree, Word mask)
{
    Require(mask && mask <= 15, "Unsupported SpeedTree geometry mask");
    RuntimeGeometry owner;
    Geometry &g = owner.Get();
    tree.GetGeometry(g, mask);
    if (mask & 1) WriteIndexed(out, g.indexed[0]);
    if (mask & 2) WriteIndexed(out, g.indexed[1]);
    if (mask & 4) WriteLeaves(out, g);
    if (mask & 8) {
        out.Put(g.billboardWidth);
        out.Put(g.billboardHeight);
        out.Put(g.billboardScale);
        out.Put(Count(g.billboardCount, MaxMaps));
        WriteArray(out, g.billboardData, g.billboardCount * 8);
    }
}

inline void WriteMaps(Packet &out, const char *const *names)
{
    out.Flag(names != nullptr);
    if (names)
        for (Word i = 0; i < MapLayers; ++i)
            out.Text(names[i]);
}

inline void WriteBank(Packet &out, Tree &tree)
{
    RuntimeBank owner;
    auto &bank = owner.Get();
    tree.GetMapBank(bank);
    WriteMaps(out, bank.branchMaps);
    out.Put(Count(bank.leafMapCount, MaxMaps));
    for (Word i = 0; i < bank.leafMapCount; ++i)
        WriteMaps(out, bank.leafMaps[i]);
    out.Put(Count(bank.unk0C, MaxMaps));
    for (Word i = 0; i < bank.unk0C; ++i)
        WriteMaps(out, bank.frondMaps[i]);
    WriteMaps(out, bank.compositeMaps);
    WriteMaps(out, bank.billboardMaps);
    out.Text(bank.shadow);
}
} // namespace dao_tree
