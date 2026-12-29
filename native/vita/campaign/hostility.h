#pragma once

#include <set>
#include <utility>
#include <vector>

namespace dao::vita::campaign {
struct GroupMember {
    unsigned group;
    bool overrideSet{}, overrideValue{};
};
struct GroupChange {
    unsigned first, second;
    bool hostile;
};

// GroupHostility keeps only the lower group under each higher group.
// During a dispatch changes are staged in order. A committing host uses
// the same list to refresh perception for the affected pairs.
class Hostility {
    std::set<std::pair<unsigned, unsigned>> pairs;
public:
    bool get(unsigned a, unsigned b) const
    {
        if (a == b) return false;
        if (a < b) std::swap(a, b);
        return pairs.count({a,b}) != 0;
    }
    bool set(unsigned a, unsigned b, int value)
    {
        if (a == b || int(get(a, b)) == value) return false;
        if (a < b) std::swap(a, b);
        if (value == 1) pairs.emplace(a, b);
        else pairs.erase({a,b});
        return true;
    }
    bool hostile(GroupMember a, GroupMember b) const
    {
        if (a.group != b.group && (a.overrideSet || b.overrideSet))
            return a.overrideValue || b.overrideValue;
        return get(a.group, b.group);
    }
    void apply(const std::vector<GroupChange> &changes)
    {
        for (auto change : changes) set(change.first, change.second, change.hostile);
    }
    std::size_t count() const { return pairs.size(); }
    const auto &entries() const { return pairs; }
};
} // namespace dao::vita::campaign
