#include "campaign/smoke.h"
#include "binding.h"
#include "Scripting/VMOpcodes.h"

namespace dao::vita::campaign {
bool smokeTest() noexcept try
{
    // Original test program. Ask whether the creature in event slot 1 is
    // the hero, and write the answer to OBJECT_SELF. No game files needed.
    namespace op = Scripting::VMOpcode;
    namespace tag = Scripting::ScriptType;
    std::vector<std::uint8_t> bytes{
        'N','C','S',' ','V','1','.','0','B', 0,0,0,0,
        op::Const, tag::Int, 0,0,0,1,
        op::Action, 0, 0,CurrentEvent,0,
        op::Action, 0, 0,EventObject,2,
        op::Action, 0, IsHero >> 8, IsHero & 255,1,
        op::Const, tag::Object, 0,0,0,0,
        op::Action, 0, SetCanUseItem >> 8, SetCanUseItem & 255,2,
        op::Return,0
    };
    bytes[12] = std::uint8_t(bytes.size());
    const ItemScript rule("check_role", std::move(bytes));
    Actor actor, other;
    actor.id = 42;
    other.id = 87;
    const Object item{100, "probe"};
    const auto allowed = rule.run({actor, actor, item});
    const auto denied = rule.run({actor, other, item});
    return allowed.allowed && !denied.allowed &&
        allowed.instructions == 7 && denied.instructions == 7 &&
        allowed.commands == 4 && denied.commands == 4;
} catch (...) {
    return false;
}
} // namespace dao::vita::campaign
