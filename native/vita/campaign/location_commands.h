#pragma once
#include "location.h"
#include "Scripting/VMOpcodes.h"
#include <deque>

class CVirtualMachine;
namespace dao::vita::campaign {
struct AreaContext;
struct AreaEffects;
namespace detail {
// The PC VM owns a deep copy per value. All script-visible values here
// are immutable for one dispatch. Each setter publishes another value.
class LocationValues {
    std::deque<ScriptLocation> values;
public:
    static constexpr int kind = Scripting::ScriptType::Location - Scripting::ScriptType::EngineStructure;
    const ScriptLocation *read(CVirtualMachine &, bool nullable = false) const;
    void push(CVirtualMachine &, ScriptLocation value);
    bool execute(CVirtualMachine &, const AreaContext &, const AreaEffects &, int command, int argc);
};
} // namespace detail
} // namespace dao::vita::campaign
