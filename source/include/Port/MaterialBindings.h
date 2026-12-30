#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <utility>

namespace dao::port
{
// Keep map locations, never sampled values. A resolved pass supplies a unique
// layout ID, so its bindings can be read in request order without collisions.
// A larger pass or an unversioned caller uses the same storage by name.
class MaterialBindings
{
  public:
    class Slot
    {
        friend class MaterialBindings;
        void *address = nullptr;
        unsigned name = 0;
        unsigned short kind = 0;
        bool local = false;

      public:
        template<class Request> static int type(const Slot *slot, Request *request)
        {
            return slot && slot->address ? slot->kind : request->GetType();
        }
    };

  private:
    static constexpr unsigned capacity = 32;
    struct Table
    {
        std::array<Slot, capacity> slots{};
        std::uint64_t layout = 0;
    };
    std::unique_ptr<Table> table;
    const void *owner = nullptr;
    std::uint64_t generation = 0;

    static unsigned index(unsigned name) { return (name ^ (name >> 5)) % capacity; }

  public:
    void start(const void *material, std::uint64_t revision)
    {
        if (!table)
            table = std::make_unique<Table>();
        else if (owner != material || generation != revision)
            *table = {};
        owner = material;
        generation = revision;
    }
    // A pass can be reloaded at the same address with different requests.
    // Reset only on a layout change. A pass with no requests skips this call.
    Slot *beginPass(std::uint64_t layout, unsigned count)
    {
        if (count > capacity)
            layout = 0;
        if (table->layout != layout)
        {
            table->slots.fill({});
            table->layout = layout;
        }
        return layout ? table->slots.data() : nullptr;
    }
    void forget(unsigned name)
    {
        if (!table)
            return;
        if (!table->layout)
            table->slots[index(name)].address = nullptr;
        else
            for (auto &slot : table->slots)
                if (slot.name == name)
                    slot.address = nullptr;
    }
    void clear() { table.reset(); }
    unsigned bytes() const { return table ? sizeof(Table) : 0; }

    // The two maps have stable node addresses. An existing provider can
    // change its borrowed pointer or resize an array without changing its
    // slot. Erase and insertion of an override call forget before reuse.
    template<unsigned Kind, class Local, class Defaults>
    auto find(unsigned name, Local &overrides, Defaults &defaults, Slot *ordered = nullptr)
    {
        using L = typename Local::mapped_type;
        using D = typename Defaults::mapped_type;
        if (!ordered && table->layout)
            beginPass(0, 0);
        Slot &s = ordered ? *ordered : table->slots[index(name)];
        if (!s.address || (!ordered && (s.kind != Kind || s.name != name)))
        {
            const auto i = overrides.find(name);
            if (i != overrides.end())
            {
                s.address = &i->second;
                s.local = true;
            }
            else
            {
                const auto d = defaults.find(name);
                if (d == defaults.end())
                    return std::pair<L *, D *>{};
                s.address = &d->second;
                s.local = false;
            }
            s.name = name;
            s.kind = Kind;
        }
        return std::pair<L *, D *>{s.local ? static_cast<L *>(s.address) : nullptr,
                                     s.local ? nullptr : static_cast<D *>(s.address)};
    }
};
} // namespace dao::port
