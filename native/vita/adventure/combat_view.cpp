#include "combat_hud.h"
#include "session.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>

namespace dao::vita::adventure {
using namespace ScriptConst;

namespace {
const char *actionVerb(int action)
{
    switch (action) {
    case PLACEABLE_ACTION_OPEN:
    case PLACEABLE_ACTION_OPEN_INVENTORY: return "Open";
    case PLACEABLE_ACTION_CLOSE: return "Close";
    case PLACEABLE_ACTION_UNLOCK: return "Unlock";
    case PLACEABLE_ACTION_DESTROY: return "Destroy";
    case PLACEABLE_ACTION_EXAMINE: return "Examine";
    case PLACEABLE_ACTION_DISARM: return "Disarm";
    case PLACEABLE_ACTION_DIALOG: return "Talk";
    case PLACEABLE_ACTION_AREA_TRANSITION: return "Travel";
    case PLACEABLE_ACTION_FLIP_COVER: return "Flip cover";
    case PLACEABLE_ACTION_USE_COVER: return "Take cover";
    case PLACEABLE_ACTION_LEAVE_COVER: return "Leave cover";
    case PLACEABLE_ACTION_TOPPLE: return "Topple";
    case PLACEABLE_ACTION_TURN_LEFT: return "Turn left";
    case PLACEABLE_ACTION_TURN_RIGHT: return "Turn right";
    default: return "Use";
    }
}
} // namespace

std::string Session::interactionHint() const
{
    if (!current || gameMode!=GM_EXPLORE || busy() || paused() || requestedDialog ||
        incapacitated(controlled())) return {};
    // Match the plain Cross button's visibility, reach and priority.
    // Rendering must never call live(), which can allocate an object ID.
    const auto target=nearest();
    if (!target || !target->visible || !target->inReach) return {};
    const auto index=target->index;
    const auto &object=active.objects.at(index);
    std::string text=lootPosition(index) ? "Loot" : talks(index) ? "Talk" :
                     actionVerb(files.rules.action(object,0));
    const auto &ids=states.at(name()).ids;
    std::string who;
    if (const auto found=ids.find(object.record);found!=ids.end())
        who=displayName(found->second,{});
    else if (const auto *title=files.rules.displayName(name(),object.record))
        who=title->literal.empty() ? label(title->ref,{}) : title->literal;
    if (!who.empty()) {
        text+=text=="Talk" ? " to " : " ";
        text+=who;
    }
    return text;
}

// Only the attack command is journaled. The shortcut picks the actor once
// on input so a later load does not depend on UI layout or target ordering.
std::optional<unsigned> Session::attackTarget()
{
    if (busy() || paused() || !current || requestedDialog || incapacitated(controlled())) return {};
    const auto list=opponents();
    const auto *state=combat.find(controlled());
    if (state && state->target!=world::unknown) {
        const auto previous=instances.find(state->target);
        if (previous!=instances.end())
            for (const auto &t : list)
                if (t.visible && t.index==previous->second) return t.index;
    }
    for (const auto &t : list) if (t.visible) return t.index;
    return {};
}

void Session::combatOverlay(Frame &frame)
{
    if (!current || busy() || paused() || !statistics || gameMode!=GM_COMBAT) return;
    const auto center=controlled();
    const auto read=context(center);
    auto describe=[&](unsigned id,std::string_view fallback,bool party) {
        CombatantHud view;
        view.name=displayName(id,fallback);
        view.controlled=id==center;
        auto meter=[&](int stat,float &now,float &maximum) {
            // Legacy imports may only have a current value. An unknown
            // maximum suppresses the bar instead of presenting a false zero.
            try {
                const float value=statistics->get(read,{},id,stat,PROPERTY_VALUE_CURRENT);
                const float total=statistics->get(read,{},id,stat,PROPERTY_VALUE_TOTAL);
                if (total>0 && std::isfinite(total) && std::isfinite(value)) {
                    maximum=total;
                    now=value;
                }
            } catch (const campaign::UnsupportedScript &) {}
        };
        meter(PROPERTY_DEPLETABLE_HEALTH,view.health,view.maxHealth);
        if (party) meter(PROPERTY_DEPLETABLE_MANA_STAMINA,view.stamina,view.maxStamina);
        return view;
    };

    CombatHud bars;
    for (const auto &member : files.party.party) {
        if (bars.count>=bars.party.size()) break;
        bars.party[bars.count++]=describe(member.id,member.id==leaderId() ? "Hero" : "Companion",true);
    }
    if (const auto *state=combat.find(center); state && state->target!=world::unknown &&
        state->target!=center && !partySlot(state->target)) {
        const auto source=body(center),other=body(state->target);
        if (source && other && !incapacitated(state->target) && visible(*source,*other)) {
            bars.target=describe(state->target,"Opponent",false);
            bars.distance=std::hypot(other->feet.x-source->feet.x,other->feet.y-source->feet.y);
        }
    }
    drawCombatHud(frame,bars);
}
} // namespace dao::vita::adventure
