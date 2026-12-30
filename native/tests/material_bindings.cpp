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
void orderedBindings()
{
    using Bindings = dao::port::MaterialBindings;
    struct Request
    {
        int calls = 0;
        int GetType() { ++calls; return 1; }
    } request;
    Bindings bindings;
    std::map<unsigned, float> values{{1, 1.f}, {32, 32.f}, {7, 7.f}};
    std::map<unsigned, float *> overrides;
    float first = 12.f, second = 15.f;
    bindings.start(&values, 0);
    auto read = [&](Bindings::Slot *slot, unsigned name) {
        require(Bindings::Slot::type(slot, &request) == 1);
        auto [local, fallback] = bindings.find<1>(name, overrides, values, slot);
        return local ? *local : fallback;
    };

    // 1 and 32 hash to the same entry. Repeated requests for a name are
    // distinct slots, and inserting an override must invalidate both.
    auto *slots = bindings.beginPass(1, 32);
    require(slots);
    for (int i = 0; i < 4; ++i)
    {
        require(read(slots, 1) == &values.at(1));
        require(read(slots + 1, 32) == &values.at(32));
        require(read(slots + 31, 1) == &values.at(1));
    }
    require(request.calls == 3);
    overrides[1] = &first;
    bindings.forget(1);
    require(read(slots, 1) == &first && read(slots + 31, 1) == &first);
    overrides[1] = &second;
    require(read(slots, 1) == &second);
    bindings.forget(1);
    overrides.erase(1);
    require(read(slots, 1) == &values.at(1) && read(slots + 31, 1) == &values.at(1));

    // A reload can keep the pass address and change the parameter list.
    slots = bindings.beginPass(2, 3);
    require(read(slots, 7) == &values.at(7));
    require(read(slots + 2, 2) == nullptr);
    values.clear();
    values.emplace(7, 70.f);
    bindings.start(&values, 1);
    require(read(bindings.beginPass(2, 3), 7) == &values.at(7));
    std::map<unsigned, float> other{{7, 700.f}};
    bindings.start(&other, 1);
    auto location = bindings.find<1>(7, overrides, other, bindings.beginPass(2, 3));
    require(location.second == &other.at(7));

    // An oversized or unversioned pass has a checked lookup for every
    // request and cannot leave a hashed entry in a later ordered layout.
    require(!bindings.beginPass(3, 33));
    require(bindings.find<1>(7, overrides, other).second == &other.at(7));
    require(!bindings.beginPass(0, 1));
    bindings.clear();
    bindings.start(&values, 1);
    require(read(bindings.beginPass(2, 3), 7) == &values.at(7));
}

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
    orderedBindings();
    materialOrder();
    std::puts("material binding tests passed");
}
