#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <string>

namespace dao::vita::campaign {
// CCParty tracks approval independently from current membership. Enabled
// followers can be neutral; a disabled follower has no entry at all.
struct FollowerApproval {
    int level{};
    unsigned description{~0u};
    std::string literal;

    void adjust(int amount)
    {
        level = int(std::clamp(static_cast<long long>(level) + amount,-100LL,100LL));
    }
};
// A null change suppresses a saved entry when approval has been disabled.
using ApprovalChanges = std::map<unsigned,std::optional<FollowerApproval>>;
} // namespace dao::vita::campaign
