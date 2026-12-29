#pragma once
#include <cstdint>
#include <vector>

namespace dao::port
{
// Mesh and blueprint names are fixed when registered. Keep one small key
// per weak handle, in the same order, under the graphics manager's mutex.
// This table never owns assets or follows an expired target.
class AssetNames
{
    std::vector<std::uint32_t> keys;

    template<class String> static std::uint32_t key(const String &name)
    {
        // ECString::EqualsNoCase folds only ASCII and compares the full length.
        std::uint32_t value = 0;
        const auto *text = name.c_str();
        const auto count = name.size();
        for (unsigned i = 0; i < count; ++i)
        {
            auto c = text[i];
            if (c >= L'A' && c <= L'Z')
                c += L'a' - L'A';
            value = value * 33u + c;
        }
        return value;
    }

  public:
    template<class String> void append(const String *name) { keys.push_back(name ? key(*name) : 0); }
    void erase(unsigned slot) { keys.erase(keys.begin() + slot); }

    template<class String, class Matches> unsigned first(const String &name, unsigned count, Matches matches) const
    {
        const auto wanted = key(name);
        // Check the live handle and full name even on a key hit. Earlier
        // duplicates still win and later ones can take over after eviction.
        for (unsigned i = 0; i < count; ++i)
            if ((keys.size() != count || keys[i] == wanted) && matches(i))
                return i;
        return count;
    }
};
} // namespace dao::port
