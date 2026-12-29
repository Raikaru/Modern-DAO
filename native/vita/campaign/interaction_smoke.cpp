#include "interaction.h"
#include "Game/ScriptConstants.h"
#include "Scripting/VMOpcodes.h"

namespace dao::vita::campaign {
namespace {
using world::Bytes;
namespace op = Scripting::VMOpcode;
namespace tag = Scripting::ScriptType;

Bytes program(std::initializer_list<std::uint8_t> code)
{
    Bytes data{'N','C','S',' ','V','1','.','0','B',0,0,0,0};
    data.insert(data.end(), code);
    data[12] = std::uint8_t(data.size());
    return data;
}
} // namespace

bool interactionSmokeTest() noexcept try
{
    // Original test programs. Forward this event to a gate handler, which
    // resolves the destination from two string locals only for the hero.
    Interactions rules;
    rules.scripts.add("forward", program({
        op::Const,tag::Resource,0,4,'g','a','t','e',
        op::Action,0,0,108,0,    // GetCurrentEvent
        op::Action,0,0,121,2,    // HandleEvent
        op::Return,0
    }));
    rules.scripts.add("gate", program({
        op::Action,0,0,108,0,    // GetCurrentEvent
        op::Action,0,0,109,1,    // GetEventCreator
        op::Action,0,1,244,1,    // IsHero
        op::JumpZero,0,0,0,0,49,
        op::Const,tag::String,0,1,'w',
        op::Const,tag::Object,0,0,0,0,
        op::Action,0,0,69,2,     // GetLocalString
        op::Const,tag::String,0,1,'a',
        op::Const,tag::Object,0,0,0,0,
        op::Action,0,0,69,2,
        op::Action,0,2,233,2,    // DoAreaTransition
        op::MoveSP,0,255,255,255,252,
        op::Return,0
    }));
    rules.appearances.emplace(77, Appearance{1, "gate"});
    InteractionState open{};
    open[0].id = ScriptConst::PLACEABLE_ACTION_AREA_TRANSITION;
    rules.states["gate"].push_back(open);
    const auto decoded = Interactions::decode(rules.encode());

    world::Area area;
    auto add = [&](std::string_view s) {
        auto at = world::Text(area.strings.size());
        area.strings.insert(area.strings.end(), s.begin(), s.end());
        area.strings.push_back(0);
        return at;
    };
    area.layout = add("sample_layout");
    world::Object root;
    root.resource = add("sample");
    area.objects.push_back(root);
    world::Object gate;
    gate.type = world::Type::placeable;
    gate.record = 1;
    gate.appearance = 77;
    gate.script = add("forward");
    gate.variables = 2;
    area.variables.push_back({add("A"),world::Value::text,add("courtyard")});
    area.variables.push_back({add("W"),world::Value::text,add("north")});
    area.objects.push_back(gate);
    area.validate();

    AreaContext context;
    context.owner.id = 4;
    context.area.id = 5;
    context.module.id = 6;
    context.hero = 7;
    context.party = {{7,"hero"},{8,"companion"}};
    unsigned lookups = 0;
    context.canEnter = [&](const Transition &t) {
        ++lookups;
        return t.area == "courtyard" && t.waypoint == "north" && t.source == context.owner.id;
    };
    const auto allowed = decoded.use(area, gate, context, 7, 0, false);
    const auto denied = decoded.use(area, gate, context, 8, 0, false);
    return lookups == 1 && allowed.transition && !denied.transition &&
           allowed.scripts == 2 && denied.scripts == 2 &&
           allowed.commands == 8 && denied.commands == 5 &&
           allowed.instructions == 17 && denied.instructions == 9;
} catch (...) {
    return false;
}
} // namespace dao::vita::campaign
