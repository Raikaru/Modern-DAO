#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <utility>

namespace dao::port
{
// A material instance alternates between depth, shadow and colour passes.
// Remember the map slots for the names they request, never the sampled values.
// One small direct-mapped table per drawn instance. A collision only repeats
// the normal tree search. This does not affect the order of parameter writes.
class MaterialBindings
{
    struct Slot
    {
        void *address = nullptr;
        unsigned name = 0;
        unsigned short kind = 0;
        bool local = false;
    };
    static constexpr unsigned capacity = 32;
    using Table = std::array<Slot, capacity>;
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
            table->fill({});
        owner = material;
        generation = revision;
    }
    void forget(unsigned name)
    {
        if (table)
            (*table)[index(name)].address = nullptr;
    }
    void clear() { table.reset(); }
    unsigned bytes() const { return table ? sizeof(Table) : 0; }

    // The two maps have stable node addresses. An existing provider can
    // change its borrowed pointer or resize an array without changing its
    // slot. Erase and insertion of an override call forget before reuse.
    template<unsigned Kind, class Local, class Defaults>
    auto find(unsigned name, Local &overrides, Defaults &defaults)
    {
        using L = typename Local::mapped_type;
        using D = typename Defaults::mapped_type;
        Slot &s = (*table)[index(name)];
        if (!s.address || s.kind != Kind || s.name != name)
        {
            const auto i = overrides.find(name);
            if (i != overrides.end())
                s = {&i->second, name, Kind, true};
            else
            {
                const auto d = defaults.find(name);
                if (d == defaults.end())
                    return std::pair<L *, D *>{};
                s = {&d->second, name, Kind, false};
            }
        }
        return std::pair<L *, D *>{s.local ? static_cast<L *>(s.address) : nullptr,
                                     s.local ? nullptr : static_cast<D *>(s.address)};
    }
};
} // namespace dao::port
