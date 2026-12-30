#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

namespace dao::port
{
// One process-wide setting lets the campaign compare both paths with
// the same executable, profile and compiler options.
inline bool useSubmissionOrder()
{
    static const bool enabled = [] {
        const char *option = std::getenv("DAO_SUBMISSION_ORDER");
        return !option || std::strcmp(option, "0") != 0;
    }();
    return enabled;
}

// A submission stage owns its scratch space. A shader or material override
// may change between passes, so keep the allocation but never reuse a key.
template <class Node> class MaterialOrder
{
    struct Entry
    {
        const void *technique, *material;
        Node *node;

        // The original comparator also uses the node as its final tie
        // breaker. Distinct nodes therefore stay in exactly the same order.
        bool operator<(const Entry &other) const
        {
            const std::less<const void *> less;
            if (technique != other.technique)
                return less(technique, other.technique);
            if (material != other.material)
                return less(material, other.material);
            return less(node, other.node);
        }
    };
    std::vector<Entry> entries;

  public:
    template <class Resolve> void sort(Node **nodes, std::size_t count, Resolve resolve)
    {
        entries.clear();
        if (count < 2)
            return;
        entries.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            auto [technique, material] = resolve(nodes[i]);
            entries.push_back({technique, material, nodes[i]});
        }
        std::sort(entries.begin(), entries.end());
        for (std::size_t i = 0; i < count; ++i)
            nodes[i] = entries[i].node;
        entries.clear();
    }
};
} // namespace dao::port
