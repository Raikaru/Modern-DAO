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
    std::vector<std::uint8_t> mapped;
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

    // Assign contiguous vertex and light-stream slots in first-use order
    // after exact duplicate merging. Keep the scalar lighting tail in place.
    // The caller supplies the validated indices of the preferred draw order.
    static void packForFetch(const Mesh &mesh, unsigned count, Index *ids,
                             const Index *order, std::vector<Index> &slots)
    {
        const unsigned prefix = count & ~3u;
        constexpr Index empty = 0xffff;
        slots.assign(prefix,empty);
        unsigned next = 0;
        auto assign = [&](Index id) {
            if (id >= prefix) return id;
            auto &slot = slots[id];
            if (slot == empty) slot = Index(next++);
            return slot;
        };
        for (unsigned i = 0; i < mesh.indexCount; ++i) assign(ids[order[i]]);
        // Include unreferenced vertices so every authored ID, including
        // those in a fallback draw, has a complete mapping.
        for (unsigned i = 0; i < mesh.vertexCount; ++i) ids[i] = assign(ids[i]);
    }

public:
    explicit VertexReuse(const Upload &input) : source(input) {}

    // Called after validation. Shared or noncontiguous ranges are legal
    // in the renderer API and stay on the original upload path.
    unsigned build() { return build([](unsigned) -> const Index * { return nullptr; }); }

    template<class DrawOrder> unsigned build(DrawOrder order)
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
        mapped.assign(h.meshes,0);
        compact.assign(source.meshes,source.meshes+h.meshes);
        std::vector<Index> table;
        unsigned largest = 0;
        offset = 0;
        for (unsigned i = 0; i < h.meshes; ++i) {
            auto &m = compact[i];
            if (m.vertexCount >= 8 && !(m.flags & (player | billboard))) {
                auto *local = ids.data()+m.firstVertex;
                const auto count = merge(source.vertices+m.firstVertex,m.vertexCount,local,table);
                // 65535 is reserved by the first-use table.
                const auto *stream = count < 65536 ? order(i) : nullptr;
                if (stream) packForFetch(m,count,local,stream,table);
                if (stream || count < m.vertexCount) {
                    mapped[i] = 1;
                    largest = std::max(largest,count);
                }
                m.vertexCount = count;
            }
            m.firstVertex = offset;
            offset += m.vertexCount;
        }
        if (!largest) {
            std::vector<Mesh>().swap(compact);
            std::vector<Index>().swap(ids);
            std::vector<std::uint8_t>().swap(mapped);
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
        if (!active() || !mapped[i]) return nullptr;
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
