#pragma once
#include <array>
#include <cstddef>

namespace dao::port
{
// Linux uses an ordered map for the original hash_map so save traversal
// stays deterministic. Keep a bounded, non-owning shortcut for live IDs.
// Only the map's mutation paths write this table. Collisions fall back to
// the map, including after the more recent object has been destroyed.
template<class T, std::size_t Slots = 8192> class ObjectIndex
{
    static_assert(Slots && (Slots & (Slots - 1)) == 0);
    struct Slot
    {
        unsigned id;
        T *value;
    };
    std::array<Slot, Slots> slots{};

    static constexpr std::size_t index(unsigned id)
    {
        // Each of the three ID pools counts up from a different high bit.
        return (id ^ (id >> 19)) & (Slots - 1);
    }

  public:
    void insert(unsigned id, T *p) { slots[index(id)] = {id, p}; }
    void erase(unsigned id)
    {
        auto &slot = slots[index(id)];
        if (slot.id == id)
            slot.value = nullptr;
    }
    void clear() { slots.fill({}); }
    T *find(unsigned id) const
    {
        const auto &slot = slots[index(id)];
        return slot.id == id ? slot.value : nullptr;
    }
};
} // namespace dao::port
