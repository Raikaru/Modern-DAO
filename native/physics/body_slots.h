#pragma once

#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dao::collision::detail {

// The first generation preserves the original collection indices. Later
// handles reuse the low bits but change generation on every release.
constexpr size_t slotStride = size_t{1} << (std::numeric_limits<size_t>::digits / 2);
constexpr size_t slotIndex(size_t handle) { return handle % slotStride; }

template<class T>
class Slots {
    static constexpr size_t none = slotStride - 1;
    struct Slot {
        size_t handle;
        size_t next;
        std::unique_ptr<T> value;
    };
    std::vector<Slot> slots;
    size_t firstFree = none;

public:
    size_t insert(std::unique_ptr<T> value)
    {
        if (firstFree == none) {
            const auto index = slots.size();
            if (index == none) throw std::length_error("physics slot limit reached");
            slots.push_back({index, none, std::move(value)});
            return index;
        }
        auto &slot = slots[firstFree];
        firstFree = slot.next;
        slot.value = std::move(value);
        return slot.handle;
    }

    T *find(size_t handle) const
    {
        const auto index = slotIndex(handle);
        if (index >= slots.size() || slots[index].handle != handle) return nullptr;
        return slots[index].value.get();
    }

    void erase(size_t handle)
    {
        if (!find(handle)) throw std::out_of_range("stale physics handle");
        const auto index = slotIndex(handle);
        auto &slot = slots[index];
        slot.value.reset();
        // Retire a slot before wrapping its generation. This also keeps
        // stale handles invalid on targets with a 32-bit size_t.
        if (handle > std::numeric_limits<size_t>::max() - slotStride) return;
        slot.handle += slotStride;
        slot.next = firstFree;
        firstFree = index;
    }

    template<class Function>
    void each(Function function)
    {
        for (auto &slot : slots)
            if (slot.value) function(*slot.value);
    }
};
} // namespace dao::collision::detail
