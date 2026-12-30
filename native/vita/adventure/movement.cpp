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
    const auto scale=std::min(gap,order.speed*seconds)/length;
    const auto moved=a.rig.role==MotionActor::Role::companion ?
        current->movePartyMember(a.rig.index+1,scale*dx,scale*dy,order.run) :
        current->moveResident(a.rig.index,scale*dx,scale*dy,order.run);
    if (moved.accepted && std::hypot(moved.feet.x-a.feet.x,moved.feet.y-a.feet.y)>.0001f)
        ++totals.npcMoves;
    else ++totals.npcBlocked;
}
} // namespace dao::vita::adventure
