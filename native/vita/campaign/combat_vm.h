#pragma once
#include "combat.h"
#include "Scripting/VMOpcodes.h"
#include <deque>

class CVirtualMachine;
namespace dao::vita::campaign {
struct AreaEffects;
namespace detail {
class LocationValues;
class CommandValues {
    std::deque<ActorCommand> values;
public:
    static constexpr int kind = Scripting::ScriptType::Command - Scripting::ScriptType::EngineStructure;
    const ActorCommand *read(CVirtualMachine &) const;
    void push(CVirtualMachine &, ActorCommand);
    bool execute(CVirtualMachine &, const AreaContext &, AreaEffects &, const LocationValues &,
                 int command, int argc);
};
int milliseconds(float seconds);
} // namespace detail
} // namespace dao::vita::campaign
