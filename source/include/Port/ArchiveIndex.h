#pragma once
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace dao::port
{
// Only for a fully loaded, immutable ERF/RIM directory. The source owns the
// names and data. The original map still determines traversal and priority.
class ArchiveIndex
{
    struct Slot
    {
        std::uint32_t hash;
        unsigned rowPlusOne;
    };
    std::vector<Slot> slots;

    template<class String> static std::uint32_t hash(const String &name)
    {
        const std::wstring_view key(name.data(), name.size());
        return static_cast<std::uint32_t>(std::hash<std::wstring_view>{}(key));
    }

  public:
    void clear() { slots.clear(); }
    bool empty() const { return slots.empty(); }

    template<class Rows> void build(const Rows &rows)
    {
        if (rows.empty())
        {
            clear();
            return;
        }
        std::size_t capacity = 1;
        while (capacity < rows.size() * 2)
            capacity *= 2;
        slots.assign(capacity, {});
        const auto mask = capacity - 1;
        for (unsigned row = 0; row < rows.size(); ++row)
        {
            const auto key = hash(rows[row].name);
            auto pos = key & mask;
            while (slots[pos].rowPlusOne)
                pos = (pos + 1) & mask;
            slots[pos] = {key, row + 1};
        }
    }

    template<class Rows, class String> auto find(Rows &rows, const String &name) const -> decltype(&rows[0])
    {
        if (slots.empty())
            return nullptr;
        const auto key = hash(name);
        const auto mask = slots.size() - 1;
        for (auto pos = key & mask; slots[pos].rowPlusOne; pos = (pos + 1) & mask)
        {
            const auto &slot = slots[pos];
            if (slot.hash == key)
            {
                auto &row = rows[slot.rowPlusOne - 1];
                if (row.name.compare(name) == 0)
                    return &row;
            }
        }
        return nullptr;
    }
};
} // namespace dao::port
