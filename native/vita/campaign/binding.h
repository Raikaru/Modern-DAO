#pragma once
#include "item.h"

class CVirtualMachine;

// The interpreter holds a Resources handle while a script is running. The
// immutable source outlives the VM, including all stack and session cleanup.
// Nested bindings on the same thread restore the previous lookup scope.
class Resource {
    Resource *previous;
public:
    const std::string &name;
    const std::vector<std::uint8_t> &bytes;
    // Static item verification covers every branch. Larger scripts also
    // need dynamic operand checks relative to the calling script's stack.
    const int stackFloor;
    unsigned rejectedOpcode{}, rejectedSubtype{};
    explicit Resource(const dao::vita::campaign::ItemScript &value);
    Resource(const std::string &key, const std::vector<std::uint8_t> &code, int floor);
    Resource(const Resource &) = delete;
    Resource &operator=(const Resource &) = delete;
    ~Resource();
};

namespace dao::vita::campaign {
namespace detail {
bool checkInstruction(const CVirtualMachine &vm, const std::uint8_t *instruction);
bool checkAreaOperand(const CVirtualMachine &vm, const std::uint8_t *instruction, int floor);
void checkAreaCode(const std::vector<std::uint8_t> &code);
}
// IDs and spelling follow the campaign command table in ScriptCommand.cpp.
enum CommandId {
    FloatToInt = 49, CurrentEvent = 108, EventObject = 117, IsFollower = 129,
    CurrentScriptName = 145, ToString = 149, GetTag = 209, HasAbility = 252,
    GetRace = 269, FollowerState = 399, IsHero = 500, GetHero = 502,
    CreatureProperty = 738, SetCanUseItem = 813
};
} // namespace dao::vita::campaign
