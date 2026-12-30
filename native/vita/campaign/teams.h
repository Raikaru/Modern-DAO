#pragma once

#include <algorithm>
#include <stdexcept>
#include <vector>

namespace dao::vita::campaign {

// This is the script team index for one loaded area. A team differs
// from a reaction group. Both actor type and insertion order matter.
struct TeamMember {
    unsigned object, type; // script object type mask
    int team;
};
class Teams {
    std::vector<TeamMember> registered;
    const TeamMember *find(unsigned id, const std::vector<TeamMember> &pending) const
    {
        for (auto it = pending.rbegin(); it != pending.rend(); ++it)
            if (it->object == id) return &*it;
        for (const auto &entry : registered) if (entry.object == id) return &entry;
        return nullptr;
    }
public:
    const auto &entries() const { return registered; }
    // Include inactive objects and those whose initial team is -1.
    // An object outside this area does not receive team assignments.
    void add(unsigned object, unsigned type, int team)
    {
        if (object == ~0u || !type || (type & (type - 1)))
            throw std::invalid_argument("Invalid area team member");
        registered.push_back({object,type,team});
    }
    void remove(unsigned object)
    {
        registered.erase(std::remove_if(registered.begin(), registered.end(),
            [=](const auto &member) { return member.object == object; }), registered.end());
    }
    int get(unsigned object, const std::vector<TeamMember> &pending = {}) const
    {
        auto *entry = find(object, pending);
        return entry ? entry->team : -1;
    }
    void assign(unsigned object, int team, std::vector<TeamMember> &pending) const
    {
        auto *entry = find(object, pending);
        if (!entry) return;
        if (pending.size() >= 1024) throw std::runtime_error("Too many staged team changes");
        pending.push_back({object,entry->type,team});
    }
    std::vector<unsigned> members(int team, unsigned type, const std::vector<TeamMember> &pending = {}) const
    {
        std::vector<unsigned> result;
        if (team == -1) return result;
        for (const auto &entry : registered)
            if (entry.team == team && entry.type == type) result.push_back(entry.object);
        for (const auto &change : pending) {
            if (change.type != type) continue;
            result.erase(std::remove(result.begin(), result.end(), change.object), result.end());
            if (change.team == team) result.push_back(change.object);
        }
        return result;
    }
    void apply(const std::vector<TeamMember> &pending)
    {
        for (auto change : pending) {
            remove(change.object);
            registered.push_back(change);
        }
    }
};
} // namespace dao::vita::campaign
