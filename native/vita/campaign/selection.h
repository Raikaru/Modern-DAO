#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace dao::vita::campaign {

// Order matters. The first selected creature is controlled, independent of
// who leads the roster. Changing selection never reorders that roster.
struct PartySelection {
    std::vector<unsigned> ids;

    bool single(unsigned id)
    {
        if (ids.size() == 1 && ids.front() == id) return false;
        ids.assign(1,id);
        return true;
    }

    bool toggle(unsigned id)
    {
        const auto it = std::find(ids.begin(),ids.end(),id);
        if (it == ids.end()) ids.push_back(id);
        else if (ids.size() > 1) ids.erase(it);
        else return false;
        return true;
    }

    template<class Members, class Eligible>
    bool cycle(const Members &active, int step, Eligible eligible)
    {
        if (ids.empty() || (step != 1 && step != -1)) return false;
        const auto it = std::find_if(active.begin(),active.end(),
                                     [&](const auto &row) { return row.id == ids.front(); });
        if (it == active.end()) return false;
        auto i = std::size_t(it - active.begin());
        for (std::size_t n = 0; n < active.size(); ++n) {
            i = step == 1 ? (i + 1) % active.size() : (i == 0 ? active.size() : i) - 1;
            const auto next = active[i].id;
            if (next != ~0u && eligible(next)) return single(next);
        }
        return false;
    }

    template<class Members, class Eligible>
    bool deselect(unsigned id, const Members &active, Eligible eligible)
    {
        const auto it = std::find(ids.begin(),ids.end(),id);
        if (it == ids.end()) return false;
        // Like CCParty::Deselect, retain the last selection on a party wipe.
        if (ids.size() == 1) return cycle(active,1,eligible);
        ids.erase(it);
        return true;
    }
};

} // namespace dao::vita::campaign
