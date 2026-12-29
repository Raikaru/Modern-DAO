#include "Port/MaterialBindings.h"
#include <cstdio>
#include <map>
#include <stdexcept>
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
    std::puts("material binding tests passed");
}
