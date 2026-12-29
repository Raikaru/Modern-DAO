#pragma once
#include "ECBase/ECList.h"
#include <algorithm>
#include <iterator>
#include <vector>

namespace dao::port
{
// Scene consumers keep list cursors while running object callbacks. Store
// stable positions alongside the pointers so a model swap can find and
// unlink its old entries without following every list link in the scene.
template<class T> class SceneObjects
{
    using List = ECBase::ECList<T>;
    struct Entry
    {
        T object;
        typename List::iterator position;
    };
    List objects;
    std::vector<Entry> order;

  public:
    explicit SceneObjects(T fallback) : objects(fallback) {}
    SceneObjects(const SceneObjects &) = delete;
    SceneObjects &operator=(const SceneObjects &) = delete;

    // The legacy cursor API needs a mutable list even for traversal.
    // Insertions and removals must go through this class.
    List &traversal() { return objects; }
    bool empty() const { return objects.empty(); }

    void push_back(T object)
    {
        objects.push_back(object);
        order.push_back({object, std::prev(objects.end())});
    }

    bool Contains(const T *value) const
    {
        return std::any_of(order.begin(), order.end(), [value](const Entry &e) { return e.object == *value; });
    }

    void ListRemoveValue(const T *value)
    {
        // ListQueue removes every occurrence. Leave all other cursors valid.
        auto end = std::remove_if(order.begin(), order.end(), [&](const Entry &e) {
            if (e.object != *value)
                return false;
            objects.erase(e.position);
            return true;
        });
        order.erase(end, order.end());
    }

    void Clear()
    {
        order.clear();
        objects.Clear();
    }

    // Only for passes that cannot add or remove objects.
    template<class Visit> void each(Visit visit) const
    {
        for (const auto &entry : order)
            visit(entry.object);
    }
};
} // namespace dao::port
