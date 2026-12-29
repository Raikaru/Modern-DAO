#pragma once

#include "layout.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace dao::vita::gxm {
// Directional light depends on the normal transform but not translation.
// Preserve instance order and let exact matches use the first stream.
// Both arrays of instance IDs are discarded before rendering begins.
struct LightStreams {
    std::vector<unsigned> source;
    std::uint64_t baked = 0, moving = 0;

    explicit LightStreams(const Upload &data) : source(data.header.instances)
    {
        std::vector<unsigned> sorted;
        sorted.reserve(source.size());
        for (unsigned i = 0; i < source.size(); ++i) {
            const auto index = data.instances[i].mesh;
            if (index >= data.header.meshes) throw std::runtime_error("Unknown instance mesh");
            const Mesh &m = data.meshes[index];
            source[i] = i;
            if (m.flags & player) continue;
            if (m.flags & billboard) moving += m.vertexCount;
            else sorted.push_back(i);
        }

        auto compare = [&](unsigned left, unsigned right) {
            const auto &a = data.instances[left], &b = data.instances[right];
            if (a.mesh != b.mesh) return a.mesh < b.mesh ? -1 : 1;
            if (a.tint != b.tint) return a.tint < b.tint ? -1 : 1;
            if (data.meshes[a.mesh].flags & unlit) return 0;
            for (unsigned column : {0u,4u,8u}) {
                const int diff = std::memcmp(a.model+column,b.model+column,3*sizeof(float));
                if (diff) return diff;
            }
            return 0;
        };
        std::sort(sorted.begin(), sorted.end(), [&](unsigned a, unsigned b) {
            const int order = compare(a,b);
            return order ? order < 0 : a < b;
        });
        for (std::size_t i = 0; i < sorted.size();) {
            const auto first = sorted[i++];
            baked += data.meshes[data.instances[first].mesh].vertexCount;
            while (i < sorted.size() && !compare(first,sorted[i])) source[sorted[i++]] = first;
        }
    }
};
} // namespace dao::vita::gxm
