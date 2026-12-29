#pragma once

#include "../renderer.h"
#include <algorithm>
#include <cstring>

namespace dao::vita::gxm {
// Upload-time tables. The source pack remains immutable and all local IDs
// in the actor, collision and animation systems retain their original meaning.
class VertexReuse {
    using Index = std::uint16_t;
    const Upload source;
    std::vector<Mesh> compact;
    std::vector<Index> ids;
    std::vector<Vertex> scratch;
    unsigned cached = ~0u;

    static unsigned hash(const Vertex &v)
    {
        std::uint32_t words[6];
        static_assert(sizeof(words) == sizeof(Vertex));
        std::memcpy(words,&v,sizeof(v));
        unsigned h = 0;
        for (auto value : words) h = (h ^ value) * 16777619u;
        return h ^ (h >> 16);
    }

    static unsigned merge(const Vertex *source, unsigned count, Index *ids,
                          std::vector<Index> &table)
    {
        // Preserve the final 0-3 scalar lanes used by CPU lighting.
        // All other vertices stay in the NEON portion of the array.
        const unsigned prefix = count & ~3u;
        unsigned size = 16;
        while (size < 2*prefix) size *= 2;
        constexpr Index empty = 0xffff;
        table.assign(size,empty);
        unsigned next = 0;
        for (unsigned i = 0; i < prefix; ++i) {
            auto address = hash(source[i]);
            // Bound upload time even with excessive hash collisions. A
            // missed match simply retains another copy of the vertex.
            unsigned original = i;
            for (unsigned probe = 0; probe < 16; ++probe) {
                auto &at = table[(address + probe) & (size-1)];
                if (at == empty) {
                    // 65535, if present, can only be the last vertex.
                    at = Index(i);
                    break;
                }
                if (!std::memcmp(&source[at],&source[i],sizeof(Vertex))) {
                    original = at;
                    break;
                }
            }
            ids[i] = original == i ? Index(next++) : ids[original];
        }
        next = (next + 3) & ~3u;
        for (unsigned i = prefix; i < count; ++i) ids[i] = Index(next++);
        return next;
    }

public:
    explicit VertexReuse(const Upload &input) : source(input) {}

    // Called after validation. Shared or noncontiguous ranges are legal
    // in the renderer API and stay on the original upload path.
    unsigned build()
    {
        const auto &h = source.header;
        unsigned offset = 0;
        for (unsigned i = 0; i < h.meshes; ++i) {
            const auto &m = source.meshes[i];
            if (m.firstVertex != offset) return h.vertices;
            offset += m.vertexCount;
        }
        if (!offset || offset != h.vertices) return h.vertices;
        ids.resize(h.vertices);
        compact.assign(source.meshes,source.meshes+h.meshes);
        std::vector<Index> table;
        unsigned largest = 0;
        offset = 0;
        for (auto &m : compact) {
            if (m.vertexCount >= 8 && !(m.flags & (player | billboard))) {
                const auto count = merge(source.vertices+m.firstVertex,m.vertexCount,
                                         ids.data()+m.firstVertex,table);
                if (count < m.vertexCount) largest = std::max(largest,count);
                m.vertexCount = count;
            }
            m.firstVertex = offset;
            offset += m.vertexCount;
        }
        if (offset == h.vertices) {
            std::vector<Mesh>().swap(compact);
            std::vector<Index>().swap(ids);
        } else {
            std::vector<Index>().swap(table);
            scratch.reserve(largest);
        }
        return offset;
    }

    const Mesh *meshes() const { return compact.empty() ? source.meshes : compact.data(); }
    bool active() const { return !compact.empty(); }

    const Index *map(unsigned i) const
    {
        const Mesh &m = source.meshes[i];
        if (!active() || compact[i].vertexCount == m.vertexCount) return nullptr;
        return ids.data()+m.firstVertex;
    }

    // At most one mesh of unpacked vertices is needed during packing
    // and baking, even for scenes with many instances of the same mesh.
    const Vertex *vertices(unsigned i)
    {
        const Mesh &m = source.meshes[i];
        const Vertex *src = source.vertices+m.firstVertex;
        if (const auto *local = map(i)) {
            if (cached != i) {
                scratch.assign(compact[i].vertexCount,Vertex{});
                for (unsigned k = 0; k < m.vertexCount; ++k)
                    scratch[local[k]] = src[k];
                cached = i;
            }
            return scratch.data();
        }
        return src;
    }
};
} // namespace dao::vita::gxm
