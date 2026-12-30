#pragma once

#include "format.h"
#include <array>
#include <type_traits>

namespace dao::vita {
// The PC save stores the equipment slot and weapon set independently.
// Keep inactive set IDs too, so switching sets cannot silently select a
// visual from the wrong inventory snapshot.
struct PartyIdentity {
    static constexpr unsigned empty = ~0u;
    std::uint32_t id = empty, activeSet = 0;
    std::array<std::array<std::uint32_t,20>,2> equipped;

    PartyIdentity() { for (auto &set : equipped) set.fill(empty); }
    bool add(unsigned item, unsigned slot, unsigned set)
    {
        if (item==empty || set>=equipped.size() || slot>=equipped[set].size() ||
            equipped[set][slot]!=empty) return false;
        equipped[set][slot] = item;
        return true;
    }

    template<class Items>
    bool matches(unsigned actor, unsigned currentSet, const Items &items) const
    {
        if (id==empty || actor!=id || activeSet!=currentSet) return false;
        PartyIdentity current;
        for (const auto &item : items)
            if (!current.add(item.id,item.slot,item.set)) return false;
        return current.equipped==equipped;
    }
};

// DAV v6/v7. Follows the existing first companion descriptor, before
// any resident table. Slots 0 and 1 retain the shared palette and each
// extra follower uses local byte bone indices, just like a resident.
struct PartyRoster {
    static constexpr unsigned capacity = 4;
    std::uint32_t count = 0; // includes the hero
    PartyMember extra[capacity-2]{};
    PartyIdentity actors[capacity];

    bool valid() const
    {
        if (!count || count>capacity) return false;
        for (unsigned i=0; i<count; ++i) {
            const auto &actor = actors[i];
            if (actor.id==PartyIdentity::empty || actor.activeSet>=actor.equipped.size()) return false;
            for (unsigned j=0; j<i; ++j) if (actors[j].id==actor.id) return false;
        }
        return true;
    }
};
static_assert(std::is_trivially_copyable_v<PartyRoster> &&
              sizeof(PartyIdentity)==168 && sizeof(PartyRoster)==740);
} // namespace dao::vita
