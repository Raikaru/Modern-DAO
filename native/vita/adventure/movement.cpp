#include "session.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace dao::vita::adventure {
using namespace ScriptConst;
namespace {
// MovementController::GetSpeed reads metres per second, not the
// similarly named clip-rate columns in the same appearance worksheet.
float movementSpeed(const campaign::AreaContext &ctx,unsigned id,bool combat,bool near,bool run)
{
    if (!ctx.worksheets || !ctx.appearance)
        throw campaign::UnsupportedScript("Missing actor movement rules");
    constexpr unsigned walk=0x958f23c8, sprint=0xa0dcd78c, battle=0x0dc3ebb2, close=0x03186054;
    const auto column=combat ? (near ? close : battle) : (run ? sprint : walk);
    float speed=5.f;
    if (const auto cell=ctx.worksheets->number(2,int(ctx.appearance(id)),column))
        std::memcpy(&speed,&*cell,sizeof(speed));
    if (ctx.effects) {
        // EffectsManager multiplies two ordered groups of live movement
        // effects. Engine parameter 1 differs from the script float array.
        const auto found=ctx.effects->byOwner.find(id);
        if (found!=ctx.effects->byOwner.end()) {
            for (int type : {9,11}) for (const auto &effect : found->second) {
                if (effect.invalid || effect.type!=type) continue;
                if (!effect.engine || effect.engine->floats.size()<2)
                    throw campaign::UnsupportedScript("Missing movement multiplier");
                speed*=effect.engine->floats[1];
            }
        }
    }
    if (!std::isfinite(speed) || speed<0) throw campaign::UnsupportedScript("Invalid actor speed");
    return speed;
}
} // namespace

std::optional<Session::Body> Session::body(unsigned id) const
{
    const auto actor=animationActor(id);
    if (!actor) return {};
    const auto &pack=scene().pack();
    if (actor->role==MotionActor::Role::resident) {
        const auto feet=scene().residentFeet(actor->index);
        if (!feet) return {};
        const auto &npc=pack.population.residents[actor->index].actor;
        return Body{*actor,*feet,npc.height,npc.radius,scene().residentYaw(actor->index).value_or(npc.yaw)};
    }
    const unsigned slot=actor->role==MotionActor::Role::hero ? 0 : actor->index+1;
    const auto *member=slot ? &scene().followerRecord(slot) : nullptr;
    const float height=member ? member->height : pack.header.height;
    const float radius=member ? member->radius : pack.header.radius;
    return Body{*actor,scene().partyFeet(slot),height,radius,scene().partyYaw(slot)};
}

bool Session::visible(const Body &from,const Body &to) const
{
    const Vec3 start{from.feet.x,from.feet.y,from.feet.z+from.height*.5f};
    const Vec3 delta{to.feet.x-start.x,to.feet.y-start.y,to.feet.z+to.height*.5f-start.z};
    return scene().interactionVisible(start,delta,world::unknown,to.placement(),from.placement());
}

campaign::ScriptVector Session::formationPosition(unsigned id,unsigned slot,
                                                 const campaign::ScriptLocation &anchor) const
{
    // PartyFollow::WouldBeLocation uses the normal walking formation,
    // even when the current area was entered with a tighter arrangement.
    struct Offset { float side,forward; };
    constexpr Offset walk[]={{-1.5f,-1.f},{1.5f,-1.f},{0,-2.5f},{-1.5f,-4.f},{1.5f,-4.f},
                             {-3,-2},{3,-2},{-1,-3},{1,-3},{-3.5f,-1},{3.5f,-1}};
    const auto source=body(id);
    if (!source) throw campaign::UnsupportedScript("Missing formation actor");
    const auto member=partySlot(id);
    const auto cap=port::physics::creatureCapsule(source->height,source->radius,member.has_value());
    const auto &grid=scene().pack().placeables.navigation;
    const auto &world=scene().physics();
    const auto p=anchor.position;
    Vec3 goal{p.x,p.y,p.z};
    if (slot<std::size(walk)) {
        auto dir=anchor.direction();
        if (controlled()==leaderId() && std::hypot(leaderDirection.x,leaderDirection.y)>=.99f)
            dir={leaderDirection.x,leaderDirection.y,0};
        const auto angle=std::atan2(dir.x,dir.y);
        const auto s=std::sin(angle), c=std::cos(angle);
        goal.x+=walk[slot].side*c+walk[slot].forward*s;
        goal.y+=walk[slot].forward*c-walk[slot].side*s;
    }
    auto clear=[&](Vec3 point) {
        for (unsigned i=0;i<renderedPartySize();++i) {
            if (member && *member==i) continue;
            const auto other=body(files.party.party[i].id);
            if (other && capsulesOverlap(point,cap,other->feet,
                    port::physics::creatureCapsule(other->height,other->radius,true))) return false;
        }
        return true;
    };
    auto project=[&](Vec3 candidate) -> std::optional<campaign::ScriptVector> {
        if (!grid.empty()) {
            const auto z=grid.clearHeight(candidate.x,candidate.y,cap.radius*.5f);
            if (!z) return {};
            candidate.z=*z;
        }
        const auto foot=world.standAt(candidate,cap);
        if (!foot || !clear(*foot)) return {};
        return campaign::ScriptVector{foot->x,foot->y,foot->z};
    };
    if (auto point=project(goal)) return *point;
    // CCArea::NearestFree first searches back towards the leader, then
    // widens the search perpendicular to that direction by half a cell.
    const float distance=std::hypot(p.x-goal.x,p.y-goal.y);
    const float dx=distance>0 ? (p.x-goal.x)/distance : 1, dy=distance>0 ? (p.y-goal.y)/distance : 0;
    const float step=grid.empty() ? cap.radius : grid.header().cell*.5f;
    const float radius=slot<std::size(walk) ? 2.f : 4.f;
    const auto rings=step>0 ? int(radius/step) : 0;
    for (int i=1;i<=rings;++i) {
        const Vec3 line{goal.x+dx*step*i,goal.y+dy*step*i,goal.z};
        if (i==1) if (auto point=project(line)) return *point;
        for (int j=-i;j<=i;++j) {
            if (auto point=project({line.x-dy*step*j,line.y+dx*step*j,line.z})) return *point;
        }
    }
    return {goal.x,goal.y,goal.z};
}

bool Session::turnActor(const Body &a,float yaw,Input &input)
{
    if (std::abs(std::remainder(yaw-a.yaw,6.28318530718f))<.001f) return true;
    if (a.rig.role==MotionActor::Role::hero) input.face=yaw;
    else if (a.rig.role==MotionActor::Role::resident) current->setResidentYaw(a.rig.index,yaw);
    else current->faceParty(a.rig.index+1,{a.feet.x+std::sin(yaw),a.feet.y+std::cos(yaw),a.feet.z});
    return false;
}

void Session::approach(unsigned id,const Body &a,Vec3 goal,float gap,Input &input)
{
    auto &order=*commands.actors.at(id).action;
    if (gap<order.bestGap) {
        order.bestGap=gap;
        order.lastProgress=ticks;
    } else if (ticks-order.lastProgress>=30) return finishOrder(id,COMMAND_FAILED_INVALID_PATH);
    const float dx=goal.x-a.feet.x, dy=goal.y-a.feet.y;
    const float length=std::hypot(dx,dy);
    if (!(length>0)) return finishOrder(id,COMMAND_FAILED_INVALID_PATH);
    if (a.rig.role==MotionActor::Role::hero) {
        const float bearing=std::atan2(dx,dy)-scene().heading();
        const float stride=std::min(1.f,gap/Scene::stepDistance);
        input.right=stride*std::sin(bearing);
        input.forward=stride*std::cos(bearing);
        return;
    }
    const auto *state=combat.find(id);
    const bool attack=order.command.type==COMMAND_TYPE_ATTACK;
    const bool inCombat=state && state->combatState!=0;
    const bool combatSpeed=attack || (state && state->combatState==1) || posture(id).combatTrees;
    if (!order.moving) {
        const auto &flags=order.command.flags;
        order.run=(attack || inCombat || (flags.size()>1 && flags[1])) && gap>2.f;
        order.moving=true;
    }
    if (attack && inCombat) {
        const auto target=body(state->target);
        const auto threshold=target ? a.radius+target->radius+1.5f+(order.nearTarget ? .25f : 0.f) : 0.f;
        order.nearTarget=length<threshold;
    }
    const auto target=movementSpeed(context(id),id,combatSpeed,order.nearTarget,order.run);
    // Match the fixed-step integer millisecond clock used by effects.
    const float seconds=(ticks%3==0 ? 34 : 33)*.001f;
    const auto change=8.f*seconds;
    order.speed+=std::clamp(target-order.speed,-change,change);
    const auto moved=current->moveToward(a.rig,goal,std::min(gap,order.speed*seconds),order.run);
    if (moved.accepted && std::hypot(moved.feet.x-a.feet.x,moved.feet.y-a.feet.y)>.0001f)
        ++totals.npcMoves;
    else ++totals.npcBlocked;
}
} // namespace dao::vita::adventure
