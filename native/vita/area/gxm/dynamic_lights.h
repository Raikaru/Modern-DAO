#pragma once

#include "../renderer.h"
#include <array>
#include <cstring>

namespace dao::vita::gxm {
// Each fallback buffer belongs to one retired frame slot. A second
// placement of a shared pose still needs its own lighting when it faces
// another way. Reuse those bytes only if every lighting input and their
// exact destination in this slot match the preceding completed upload.
class DynamicLights {
    struct Entry {
        const std::uint32_t *destination;
        unsigned mesh, tint, revision;
        std::array<float,9> basis;
        bool animated;

        bool matches(const Entry &next) const {
            return destination == next.destination && mesh == next.mesh && tint == next.tint &&
                   animated == next.animated && (!animated || (revision && revision == next.revision)) &&
                   !std::memcmp(basis.data(),next.basis.data(),sizeof(float)*basis.size());
        }
    };
    std::vector<Entry> entries;
    unsigned prior = 0, used = 0;
    bool complete = false;

public:
    // Opaque batches are grouped by mesh. Identical poses facing the
    // same direction can share this frame's stream, including on the
    // first view of a crowd. Stop at a different mesh or one full roster.
    static std::size_t source(const std::vector<Batch> &batches, std::size_t i)
    {
        const auto &b = batches[i];
        if (!b.animated || !b.poseRevision) return i;
        for (auto j = i; j && i-j < ScenePopulation::capacity;) {
            const auto &other = batches[--j];
            if (other.mesh != b.mesh) break;
            if (other.animated == b.animated && other.poseRevision == b.poseRevision &&
                other.tint == b.tint && !std::memcmp(other.model.data(),b.model.data(),12*sizeof(float)))
                return j;
        }
        return i;
    }

    void invalidate() { complete = false; }

    void begin()
    {
        prior = complete ? used : 0;
        used = 0;
        // A failed upload must never publish a partially updated table.
        complete = false;
    }

    bool reuse(const Batch &batch, const std::uint32_t *destination)
    {
        const auto &m = batch.model;
        const Entry next{destination,batch.mesh,batch.tint,batch.poseRevision,
                         {m[0],m[1],m[2],m[4],m[5],m[6],m[8],m[9],m[10]},batch.animated != nullptr};
        const auto i = used++;
        if (i < prior && entries[i].matches(next)) return true;
        if (i == entries.size()) entries.push_back(next);
        else entries[i] = next;
        return false;
    }

    void finish() { complete = true; }
    std::size_t bytes() const { return entries.capacity()*sizeof(Entry); }
};
} // namespace dao::vita::gxm
