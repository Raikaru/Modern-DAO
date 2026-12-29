#pragma once

#include "visibility.h"

namespace dao::vita::gxm {
// Reorder only immutable solid triangles. Keep the authored stream for
// translucent draws. Reserve at most one extra MiB of indices per area.
class IndexOrder {
    using Index = std::uint16_t;
    static constexpr Index none = 0xffff;
    static constexpr unsigned cache = 16;
    static_assert(maxIndexBatch + cache + 1 < none);

public:
    static constexpr unsigned capacity = (1u << 20) / sizeof(Index);

    // The loader has already validated all local indices. Work within
    // one hardware draw at a time so every adjacency link fits in 16 bits.
    bool append(const Mesh &mesh, const Index *source, std::vector<Index> &output)
    {
        if (!useBounds(mesh) || mesh.flags & (cutout | billboard) || mesh.vertexCount > indexLimit ||
            mesh.indexCount > capacity || output.size() > capacity - mesh.indexCount)
            return false;

        const auto start = output.size();
        unsigned before = 0, after = 0;
        for (unsigned i = 0; i < mesh.indexCount; i += maxIndexBatch) {
            const auto count = std::min<unsigned>(maxIndexBatch, mesh.indexCount-i);
            const auto *src = source+i;
            const auto original = measure(src, count, mesh.vertexCount);
            before += original.misses;
            if (original.distinct * 2 > original.misses) {
                // Even a perfect cache cannot save half the transforms.
                if (mesh.indexCount <= maxIndexBatch) return false;
                output.insert(output.end(), src, src+count);
                after += original.misses;
                continue;
            }
            const auto cursor = output.size();
            walk(src, count, mesh.vertexCount, output);
            after += measure(output.data()+cursor, count, mesh.vertexCount).misses;
        }
        if (after * 2 <= before) {
            if (output.size() & 1) output.push_back(0); // Word-align the next draw.
            return true;
        }
        output.resize(start);
        return false;
    }

private:
    struct Reuse { unsigned misses = 0, distinct = 0; };

    // A small FIFO estimates vertex reuse at load time.
    Reuse measure(const Index *src, unsigned count, unsigned vertices)
    {
        live.assign(vertices, 0);
        Reuse result;
        unsigned stamp = cache + 1;
        for (unsigned i = 0; i < count; ++i) {
            auto &last = live[src[i]];
            if (!last) ++result.distinct;
            if (stamp-last > cache) {
                last = Index(stamp++);
                ++result.misses;
            }
        }
        return result;
    }

    void walk(const Index *src, unsigned count, unsigned vertices, std::vector<Index> &out)
    {
        // Reverse insertion retains input order in every vertex's fan.
        head.assign(vertices, none);
        live.assign(vertices, 0);
        next.resize(count);
        emitted.assign(count/3, 0);
        for (unsigned i = count; i > 0;) {
            const auto v = src[--i];
            next[i] = head[v];
            head[v] = Index(i);
            ++live[v];
        }

        unsigned first = 0;
        auto center = src[0];
        for (;;) {
            Index best = none, neighbor = 0;
            for (auto at = head[center]; at != none; at = next[at]) {
                const unsigned triangle = at / 3;
                if (emitted[triangle]) continue;
                emitted[triangle] = 1;
                for (unsigned k = 0; k < 3; ++k) {
                    const auto v = src[triangle*3+k];
                    out.push_back(v); // Never change a triangle's winding.
                    const auto remaining = --live[v];
                    if (v != center && remaining && remaining < best) {
                        best = remaining;
                        neighbor = v;
                    }
                }
            }
            // Finish a nearby vertex with a short fan, or start the next
            // disconnected piece. Each triangle and link is visited once.
            if (best != none && live[neighbor]) {
                center = neighbor;
            } else {
                while (first < emitted.size() && emitted[first]) ++first;
                if (first == emitted.size()) break;
                center = src[first*3];
            }
        }
    }

    std::vector<Index> head, next, live;
    std::vector<std::uint8_t> emitted;
};
} // namespace dao::vita::gxm
