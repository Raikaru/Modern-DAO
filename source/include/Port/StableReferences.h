#pragma once
#include <algorithm>
#include <memory>
#include <vector>

namespace dao::port
{
// A SafePointer registers its own address. Sorting the pointers themselves
// repeatedly removes and re-adds registrations in every object's light list.
// Give each registration a stable address and reorder only the owning handles.
template<class T> class StableReferences
{
    std::vector<std::unique_ptr<T>> entries;

  public:
    unsigned size() const { return static_cast<unsigned>(entries.size()); }
    T &operator[](unsigned i) { return *entries[i]; }
    void push_back(const T &value) { entries.push_back(std::make_unique<T>(value)); }

    void RemoveAtSwap(unsigned i)
    {
        if (i >= size())
            return;
        if (i != size() - 1)
            std::swap(entries[i], entries.back());
        entries.pop_back();
    }

    template<class Before> void sort(Before before)
    {
        std::sort(entries.begin(), entries.end(), [&](const auto &a, const auto &b) {
            return before(*a, *b);
        });
    }
};
} // namespace dao::port
