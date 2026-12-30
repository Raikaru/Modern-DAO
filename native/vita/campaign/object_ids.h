#pragma once

#include "area.h"
#include <algorithm>
#include <set>

namespace dao::vita::campaign {
// A script can create several kinds of objects in the same call. Preview
// their IDs without changing the session or reusing a reserved save ID.
inline unsigned previewObjectId(unsigned next,const std::set<unsigned> &reserved,unsigned ordinal=0)
{
    while (next!=~0u) {
        if (!reserved.count(next)) {
            if (!ordinal) return next;
            --ordinal;
        }
        ++next;
    }
    throw UnsupportedScript("Object ID limit");
}

inline void validateIssuedIds(const AreaEffects &effects,unsigned next,const std::set<unsigned> &reserved)
{
    if (effects.issuedIds.size()>AreaEffects::maxIssuedIds)
        throw UnsupportedScript("Object creation limit");
    for (auto id : effects.issuedIds) {
        if (id!=previewObjectId(next,reserved)) throw UnsupportedScript("Unexpected new object ID");
        next=id+1;
    }
}

// Destination-area actors may already have been allocated after the
// staged IDs. Applying the source event must never rewind that sequence.
inline void commitIssuedIds(const AreaEffects &effects,unsigned &next)
{
    if (!effects.issuedIds.empty()) next=std::max(next,effects.issuedIds.back()+1);
}
} // namespace dao::vita::campaign
