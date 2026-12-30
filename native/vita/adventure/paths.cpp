#include "paths.h"
#include "session.h"
#include "Game/ScriptConstants.h"

#include <limits>
#include <utility>

namespace dao::vita::adventure {
using namespace ScriptConst;

void Session::advancePath(unsigned id,RunningOrder &action,Input &input)
{
    const auto moving=body(id);
    if (!moving) return finishOrder(id,COMMAND_FAILED);
    if (action.subactions.empty()) {
        const auto *state=combat.find(id);
        bool drawn=false;
        if (const auto *items=equipmentFor(id)) {
            const auto actor=items->holders.find(id);
            drawn=actor!=items->holders.end() && actor->second.templateWeaponsDrawn.value_or(false);
        }
        auto &step=action.subactions.emplace_back();
        static_cast<campaign::ActionData &>(step)=action.command;
        step.type=PathStep::subaction;
        if (step.integers.size()<6) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
        step.integers[2]=drawn || (state && state->combatState!=0) ? 1 : 2;
    }
    auto &step=action.subactions.front();
    if (step.type!=PathStep::subaction) return deferOrder(id,"Pending waypoint subaction");
    if (action.stage==RunningOrder::Stage::begin) {
        action.stage=RunningOrder::Stage::approach;
        action.bestGap=std::numeric_limits<float>::infinity();
        action.lastProgress=ticks;
    }
    const auto feet=moving->feet;
    auto plan=updatePath(step,{feet.x,feet.y,feet.z},[&](campaign::ScriptVector point,float range) {
        const Vec3 seed{point.x,point.y,point.z};
        const auto nearby=[&](Vec3 p) { return std::hypot(p.x-seed.x,p.y-seed.y)<=range; };
        std::optional<Vec3> safe;
        if (moving->rig.role==MotionActor::Role::resident)
            safe=scene().resolveResidentPosition({moving->rig.index,seed,{},true});
        else {
            const auto cap=port::physics::creatureCapsule(moving->height,moving->radius,true);
            safe=scene().physics().safePosition(seed,cap,scene().pack().placeables.navigation,false,nearby);
        }
        return safe && nearby(*safe) ? campaign::ScriptVector{safe->x,safe->y,safe->z} : point;
    });
    switch (plan.status) {
    case PathStep::invalid: return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
    case PathStep::moving:
        return approach(id,*moving,{plan.goal.x,plan.goal.y,plan.goal.z},plan.gap,input);
    case PathStep::complete: return finishOrder(id,COMMAND_SUCCESSFUL);
    case PathStep::reached:
        action.bestGap=std::numeric_limits<float>::infinity();
        action.lastProgress=ticks;
        campaign::AreaEvent event;
        event.type=EVENT_TYPE_REACHED_WAYPOINT;
        event.creator=event.target=id;
        event.integers={plan.index,plan.count};
        // RunEventScript can clear or replace the current action.
        return actorEvent(id,std::move(event));
    }
}
} // namespace dao::vita::adventure
