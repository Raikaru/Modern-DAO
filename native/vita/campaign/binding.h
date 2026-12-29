#pragma once
#include "item.h"

// The interpreter holds a Resources handle while a script is running. The
// immutable source outlives the VM, including all stack and session cleanup.
// Nested bindings on the same thread restore the previous lookup scope.
class Resource {
    Resource *previous;
public:
    const dao::vita::campaign::ItemScript &script;
    explicit Resource(const dao::vita::campaign::ItemScript &value);
    Resource(const Resource &) = delete;
    Resource &operator=(const Resource &) = delete;
    ~Resource();
};

namespace dao::vita::campaign {
// IDs and spelling follow the campaign command table in ScriptCommand.cpp.
enum CommandId {
    FloatToInt = 49, CurrentEvent = 108, EventObject = 117, IsFollower = 129,
    CurrentScriptName = 145, ToString = 149, GetTag = 209, HasAbility = 252,
    GetRace = 269, FollowerState = 399, IsHero = 500, GetHero = 502,
    CreatureProperty = 738, SetCanUseItem = 813
};
} // namespace dao::vita::campaign
