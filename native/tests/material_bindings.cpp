#include "Port/MaterialBindings.h"
#include "Port/MaterialOrder.h"
#include <array>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
void require(bool pass)
{
    if (!pass)
        throw std::runtime_error("material binding differs from live maps");
}

void overrides()
{
    using Params = std::map<unsigned, float>;
    dao::port::MaterialBindings bindings;
    Params defaults{{42, 4.f}};
    std::map<unsigned, float *> overrides;
    float a = 1.f, b = 2.f;
    bindings.start(&defaults, 0);
    require(bindings.bytes() > 0);
    auto read = [&] {
        auto [value, fallback] = bindings.find<1>(42, overrides, defaults);
        return value ? *value : fallback;
    };
    require(read() == &defaults.at(42));
    bindings.forget(42);
    overrides[42] = &a;
    require(read() == &a);
    // Borrowed parameters can change address without a map mutation.
    overrides.at(42) = &b;
    require(read() == &b);
    bindings.forget(42);
    overrides.erase(42);
    require(read() == &defaults.at(42));
    defaults.clear();
    bindings.start(&defaults, 1);
    require(read() == nullptr);
    defaults[42] = 3.f;
    require(read() == &defaults.at(42));
    require(*read() == 3.f);
    Params replacement{{42, 12.f}};
    bindings.start(&replacement, 1);
    require(bindings.find<1>(42, overrides, replacement).second == &replacement.at(42));
    bindings.clear();
    require(!bindings.bytes());
    bindings.forget(42);
    bindings.start(&defaults, 0);
    require(read() == &defaults.at(42));
}

// Compare against the live three-way lookup, including repeated node
// identities and null handles. Refresh overrides between consecutive passes.
void materialOrder()
{
    struct Node
    {
        const int *technique, *material;
    };
    std::array<int, 23> materials{};
    std::array<Node, 257> nodes{};
    dao::port::MaterialOrder<Node> order;
    auto less = [](const Node *a, const Node *b) {
        std::less<const void *> compare;
        if (a->technique != b->technique)
            return compare(a->technique, b->technique);
        if (a->material != b->material)
            return compare(a->material, b->material);
        return compare(a, b);
    };

    for (unsigned pass = 0; pass < 6; ++pass)
    {
        for (unsigned i = 0; i < nodes.size(); ++i)
        {
            nodes[i].technique = (i + pass) % 5 ? &materials[(i + pass) % 3] : nullptr;
            nodes[i].material = (i + pass) % 7 ? &materials[(2 * i + pass) % materials.size()] : nullptr;
        }
        for (auto count : {0u, 1u, 2u, 63u, 64u, 65u, 257u, 513u})
        {
            std::vector<Node *> actual;
            for (unsigned i = 0; i < count; ++i)
                actual.push_back(&nodes[(i * 71 + pass * 17) % nodes.size()]);
            auto expected = actual;
            std::sort(expected.begin(), expected.end(), less);
            unsigned calls = 0;
            order.sort(actual.data(), actual.size(), [&](Node *node) {
                ++calls;
                return std::make_pair(node->technique, node->material);
            });
            if (actual != expected || calls != (count < 2 ? 0 : count))
                throw std::runtime_error("material ordering differs from live lookup");
        }
    }
}

void interleavedTypes()
{
    dao::port::MaterialBindings bindings;
    std::map<unsigned, std::vector<float>> arrays;
    std::map<unsigned, float> floats, defaults;
    bindings.start(&defaults, 0);
    for (unsigned i = 0; i < 512; ++i)
    {
        defaults.emplace(i, float(i));
        arrays[i].push_back(float(i));
    }
    for (unsigned i = 0; i < 512; ++i)
    {
        require(bindings.find<1>(i, floats, defaults).second == &defaults.at(i));
        auto value = bindings.find<3>(i, arrays, arrays);
        require(value.first == &arrays.at(i) && !value.second);
        arrays.at(i).resize(64);
        require(bindings.find<3>(i, arrays, arrays).first->size() == 64);
    }
    // Different names can use the same cache slot.
    for (unsigned i = 512; i > 0; --i)
        require(bindings.find<1>(i - 1, floats, defaults).second == &defaults.at(i - 1));
}
} // namespace

int main()
{
    overrides();
    interleavedTypes();
    materialOrder();
    std::puts("material binding tests passed");
}
