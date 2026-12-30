#include "session.h"
#include "campaign/away_goal.h"
#include "campaign/effect_stage.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
using namespace ScriptConst;
namespace {
constexpr int executeEffect=0x20,weaponPosture=0x27,turn=0x29;
constexpr int jumpStep=0x21,waitStep=0x24,playStep=0x25,effectStep=0x33;

template<typename T> T at(const std::vector<T> &values,std::size_t index)
{
    return index<values.size() ? values[index] : T{};
}

int milliseconds(double seconds)
{
    if (!(seconds>=0 && seconds*1000<std::numeric_limits<int>::max()))
        throw campaign::UnsupportedScript("Unsupported animation duration");
    return int(std::lround(seconds*1000.));
}

int elapsed(const RunningOrder &action,std::uint64_t now)
{
    const auto delta=now>=action.started ? now-action.started : 0;
    const auto limit=std::uint64_t(std::numeric_limits<int>::max());
    if (delta>limit) return int(limit);
    return int(std::min(limit,delta*1000/30+action.elapsedOffset));
}

bool looping(const campaign::Worksheets &tables,int animation)
{
    return (tables.number(0,animation,0x12a02374).value_or(0)&1)!=0;
}
} // namespace

void Session::deferOrder(unsigned id,const char *reason)
{
    auto &entry=commands.actors.at(id);
    if (!entry.action || entry.action->suspended) return;
    entry.action->suspended=true;
    ++totals.ordersDeferred;
    failure=reason;
    if (entry.action->command.playerIssued) say("COMMAND UNAVAILABLE");
}

void Session::finishOrder(unsigned id,int result)
{
    auto &entry=commands.actors.at(id);
    const auto &command=entry.action->command;
    const bool deactivate=deactivatesOnEnd(id,command,files.party.party);
    if (auto done=commandComplete(id,command,result)) {
        if (posted.size()>=4096) throw campaign::UnsupportedScript("Campaign event queue full");
        posted.emplace(ticks+1,std::move(*done));
    }
    releaseHeld(id,result!=COMMAND_SUCCESSFUL);
    if (auto *state=combat.find(id); state && state->current) combat.finish(id);
    if (result<0) {
        if (auto actor=animationActor(id)) current->stopMotion(*actor);
        if (command.playerIssued && result!=COMMAND_FAILED_COMMAND_CLEARED)
            say(result==COMMAND_FAILED_INVALID_PATH ? "PATH BLOCKED" : "COMMAND FAILED");
    }
    entry.finish();
    ++totals.ordersFinished;
    if (deactivate) {
        campaign::AreaEffects effects;
        effects.activeChanges.emplace_back(id,false);
        dispatch(instances.at(id),std::move(effects));
    }
}

void Session::advanceCommands(Input &input,Input &leaderInput)
{
    // Capture IDs before calling a script. Newly issued commands for
    // another actor must not run earlier just because its ID sorts later.
    commandActors.clear();
    for (const auto &[id,queue] : commands.actors) {
        if (!queue.action && queue.waiting.empty()) continue;
        if (queue.action && queue.action->suspended) continue;
        if (animationActor(id)) commandActors.push_back(id);
    }
    for (unsigned id : commandActors) {
        if (busy() || paused() || requestedDialog) break;
        if (!animationActor(id)) continue;
        try {
            updateOrder(id,id==leaderId()?leaderInput:input);
        } catch (const std::runtime_error &error) {
            ++totals.eventErrors;
            deferOrder(id,error.what());
        }
    }
}

void Session::updateOrder(unsigned id,Input &input)
{
    auto &entry=commands.actors.at(id);
    if (entry.start(ticks)) ++totals.ordersStarted;
    if (!entry.action || entry.action->suspended) return;
    auto &action=*entry.action;
    const auto &command=action.command;
    if (id==controlled() && !command.isStatic && command.playerIssued) {
        if (action.protectedAction) {
            input.right=input.forward=0;
        } else if (std::hypot(input.right,input.forward)>.001f || input.reset) {
            return finishOrder(id,COMMAND_FAILED_COMMAND_CLEARED);
        }
    }
    if (command.type==weaponPosture || command.type==COMMAND_TYPE_SWITCH_WEAPON_SETS)
        return advanceWeapon(id,action,*animationActor(id));
    if (command.type==COMMAND_TYPE_MOVE_TO_POINTS)
        return advancePath(id,action,input);
    if (action.subactions.size()>1) return deferOrder(id,"Pending multipart subaction");
    const auto *step=action.subactions.empty() ? nullptr : &action.subactions.front();
    if (step && action.stage==RunningOrder::Stage::begin) {
        if (step->startDelayMs>0 && !action.elapsedMs(ticks,unsigned(step->startDelayMs))) return;
        action.elapsedOffset=unsigned(std::max(0,step->elapsedMs));
        if (step->startDelayMs>0) {
            action.started=ticks;
            action.subactions.front().startDelayMs=0;
        }
    }
    switch (command.type) {
    case COMMAND_TYPE_USE_ABILITY:
        if (step) return deferOrder(id,"Pending ability subaction");
        return advanceAbility(id,input);
    case COMMAND_TYPE_ATTACK:
        if (step) return deferOrder(id,"Pending attack subaction");
        return advanceAttack(id,input);
    case COMMAND_TYPE_WAIT: {
        if (step && step->type!=waitStep) return deferOrder(id,"Unexpected wait stage");
        if (action.stage==RunningOrder::Stage::begin) {
            const auto &data=step ? step->integers : command.integers;
            const auto length=step && step->durationMs ? step->durationMs : at(data,0);
            action.timing.durationMs=unsigned(std::max(0,length));
            action.stage=RunningOrder::Stage::playing;
        }
        if (unsigned(elapsed(action,ticks))>=action.timing.durationMs) {
            const auto living=alive(context(id),id);
            if (!living) return deferOrder(id,"Missing waiting actor health");
            finishOrder(id,*living ? COMMAND_SUCCESSFUL : COMMAND_FAILED);
        }
        return;
    }
    case COMMAND_TYPE_JUMP_TO_LOCATION: {
        if (step && step->type!=jumpStep) return deferOrder(id,"Unexpected jump stage");
        const campaign::ActionData &args=step ? static_cast<const campaign::ActionData &>(*step) : command;
        if (args.objects.empty() || args.vectors.size()<2) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
        auto &state=states.at(name());
        if (args.objects.front()!=state.id) return deferOrder(id,"Jump needs a different area");
        const auto living=alive(context(id),id);
        if (!living) return deferOrder(id,"Missing jumping actor health");
        if (!*living) return finishOrder(id,COMMAND_FAILED);
        const auto model=positionModel(id);
        if (model==world::unknown) return deferOrder(id,"Jump needs a resident actor");
        const auto destination=args.vectors[0],facing=args.vectors[1];
        // JumpToLocation resolves against the scene when the subaction
        // starts. A failed search leaves the old position and yaw intact.
        const auto goal=current->resolveResidentPosition(
            {model,{destination.x,destination.y,destination.z},{},at(args.flags,0)!=0});
        if (!goal) return finishOrder(id,COMMAND_FAILED);
        const auto yaw=std::atan2(facing.x,facing.y);
        if (!current->setResidentPositions({{model,*goal,yaw}}))
            return finishOrder(id,COMMAND_FAILED);
        state.positions[active.objects.at(instances.at(id)).record]=*goal;
        current->stopMotion(*animationActor(id));
        return finishOrder(id,COMMAND_SUCCESSFUL);
    }
    case COMMAND_TYPE_DEATHBLOW:
        return advanceDeathblow(id,action,input);
    case COMMAND_TYPE_PLAY_ANIMATION:
        if (step && step->type!=playStep) return deferOrder(id,"Unexpected animation stage");
        return advanceAnimation(id,action,*animationActor(id));
    case executeEffect:
        if (step && step->type!=effectStep) return deferOrder(id,"Unexpected effect stage");
        return advanceEffect(id,action,*animationActor(id));
    case turn: case COMMAND_TYPE_MOVE_TO_LOCATION: case COMMAND_TYPE_MOVE_TO_OBJECT:
        if (step) return deferOrder(id,"Pending motion subaction");
        return advanceMove(id,action,input);
    default:
        return deferOrder(id,"Unavailable campaign command");
    }
}

std::optional<campaign::ScriptVector> Session::awayGoal(const Body &actor,
                                                      campaign::ScriptVector target,float distance)
{
    const auto &grid=scene().pack().placeables.navigation;
    if (grid.empty()) throw campaign::UnsupportedScript("Missing navigation grid for move-away order");
    const auto radius=std::max(.1f,.6f*actor.radius); // CCCreature::SetupMovementPath
    const auto from=actor.feet;
    const auto probe=[&](float x,float y) -> std::optional<campaign::AwayPoint> {
        const auto z=grid.clearHeight(x,y,radius*.5f);
        if (!z || !grid.canWalkStraight(from.x,from.y,x,y,radius)) return {};
        // NAV1 has the walkable surface. Dynamic occupancy comes from
        // the current scene, excluding this actor's own controller.
        const Vec3 end{x,y,*z};
        if (actor.rig.role==MotionActor::Role::resident)
            return campaign::AwayPoint{*z,scene().canStandResident(actor.rig.index,end)};
        const auto self=actor.rig.role==MotionActor::Role::hero ? 0u : actor.rig.index+1;
        const auto cap=port::physics::creatureCapsule(actor.height,actor.radius,true);
        bool clear=scene().physics().standAt(end,cap).has_value();
        for (unsigned slot=0;clear && slot<renderedPartySize();++slot) {
            if (slot==self) continue;
            const auto other=body(files.party.party.at(slot).id);
            if (other && capsulesOverlap(end,cap,other->feet,
                port::physics::creatureCapsule(other->height,other->radius,true))) clear=false;
        }
        return campaign::AwayPoint{*z,clear};
    };
    return campaign::chooseAwayGoal({from.x,from.y,from.z},target,distance,actor.radius,awaySeed,probe);
}

void Session::advanceMove(unsigned id,RunningOrder &action,Input &input)
{
    const auto moving=body(id);
    if (!moving) return finishOrder(id,COMMAND_FAILED);
    auto &command=action.command;
    const bool object=command.type==COMMAND_TYPE_MOVE_TO_OBJECT;
    if (action.stage==RunningOrder::Stage::begin) {
        const int wait=at(command.integers,0);
        if (command.type==COMMAND_TYPE_MOVE_TO_LOCATION && wait>0 && !action.elapsedMs(ticks,unsigned(wait)))
            return;
        action.stage=command.type==turn ? RunningOrder::Stage::complete : RunningOrder::Stage::approach;
        action.bestGap=std::numeric_limits<float>::infinity();
        action.lastProgress=ticks;
    }
    if (action.stage==RunningOrder::Stage::approach) {
        campaign::ScriptVector goal;
        if (object) {
            if (command.objects.empty()) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
            const auto target=location(command.objects.front());
            if (!target) return finishOrder(id,COMMAND_FAILED_TARGET_DESTROYED);
            goal=target->position;
            if (const auto away=at(command.floats,4); away!=0) {
                if (!at(command.flags,13) && health(command.objects.front()).value_or(1.f)<1.f)
                    return finishOrder(id,COMMAND_FAILED_TARGET_DESTROYED);
                if (!at(command.flags,3)) {
                    const auto point=awayGoal(*moving,goal,away);
                    if (!point) return finishOrder(id,COMMAND_FAILED_INVALID_PATH);
                    const auto p=moving->feet;
                    command.vectors={goal,*point,{p.x,p.y,p.z},goal};
                    if (command.flags.size()<4) command.flags.resize(4);
                    command.flags[3]=1;
                }
                if (command.vectors.size()<2) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
                command.vectors[0]=goal;
                goal=command.vectors[1];
            }
        } else {
            if (command.vectors.empty()) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
            goal=command.vectors.front();
        }
        const auto feet=moving->feet;
        const float dx=goal.x-feet.x,dy=goal.y-feet.y;
        const float gap=std::hypot(dx,dy)-(object ? std::max(0.f,at(command.floats,0)) : 0.f);
        if (gap>.01f) return approach(id,*moving,{goal.x,goal.y,goal.z},gap,input);
        if (std::abs(goal.z-feet.z)>moving->height)
            return finishOrder(id,COMMAND_FAILED_INVALID_PATH);
        action.stage=RunningOrder::Stage::complete;
    }
    const auto facing=at(command.vectors,command.type==turn ? 0 : 1);
    if (!object && (facing.x!=0 || facing.y!=0)) {
        const float angle=std::atan2(facing.x,facing.y);
        if (!turnActor(*moving,angle,input)) return;
    }
    finishOrder(id,COMMAND_SUCCESSFUL);
}

unsigned Session::resolveAnimation(MotionActor actor,unsigned row,unsigned partnerAppearance) const
{
    // Anim_base provides a model fallback chain. Cycles and missing
    // clips must not turn an unknown row into an arbitrary animation.
    for (int i=0;i<5 && row && row!=~0u;++i) {
        if (row==1 || scene().hasMotion(actor,row,partnerAppearance)) return row;
        if (!files.tables) break;
        const auto next=files.tables->number(0,int(row),0xc47761f2).value_or(0);
        if (next==row) break;
        row=next;
    }
    return 0;
}

// CSSubActionHandler::PlayAnimation has a distinct path for an explicit
// successor or a requested TransitionTo. Retain the native step fields so
// an imported command can start in the middle of the repeated segment.
void Session::advanceTransition(unsigned id,RunningOrder &action,MotionActor actor)
{
    if (!files.tables) return deferOrder(id,"Missing animation transitions");
    if (action.subactions.empty()) {
        const auto &cmd=action.command;
        auto &s=action.subactions.emplace_back();
        s.type=playStep;
        s.uninterruptible=!at(cmd.flags,7);
        s.integers.resize(8);
        for (unsigned i : {0u,2u,4u,5u,7u}) s.integers[i]=at(cmd.integers,i);
        s.floats=cmd.floats;
        s.flags={0,0,0,0,at(cmd.flags,4)};
    }
    auto &s=action.subactions.front();
    if (at(s.flags,1) || at(s.flags,2)) return deferOrder(id,"Missing animation placement");
    if (s.integers.size()<6) s.integers.resize(6);
    if (s.flags.empty()) s.flags.resize(1);
    int &row=s.integers[0],&state=s.integers[3];
    const int count=s.integers[2];
    const auto &rules=*files.tables;
    auto start=[&](int requested,int segment,float speed) {
        if (requested<=0) return false;
        const auto resolved=resolveAnimation(actor,unsigned(requested));
        if (!resolved) return false;
        const float seconds=resolved==1 ? 0 : scene().motionDuration(actor,resolved)/speed;
        const bool loop=looping(rules,int(resolved));
        int length=milliseconds(seconds);
        if (!s.flags[0] && at(s.flags,3)) length-=length/5;
        if (loop && segment!=2) {
            if (count>0 && length>std::numeric_limits<int>::max()/count) return false;
            length=count<0 ? 0 : length*count;
            segment=1;
        }
        if (resolved==1) current->stopMotion(actor);
        else if (!current->playMotion(actor,resolved,seconds,loop)) return false;
        if (resolved!=unsigned(requested)) ++totals.motionFallbacks;
        row=requested;
        state=segment;
        action.playing=int(resolved);
        action.protectedAction=s.uninterruptible;
        action.stage=RunningOrder::Stage::playing;
        s.durationMs=length;
        s.elapsedMs=0;
        action.started=ticks;
        action.elapsedOffset=0;
        s.flags[0]=1;
        return true;
    };
    if (action.stage==RunningOrder::Stage::begin) {
        const auto rate=at(s.floats,3);
        if (s.flags[0]) {
            const auto stored=s.durationMs;
            const auto offset=action.elapsedOffset;
            if (!start(row,state,rate>0?rate:1.f)) return deferOrder(id,"Missing resumed animation");
            s.durationMs=stored;
            action.elapsedOffset=offset;
        } else if (!start(row,0,rate>0?rate:1.f)) return deferOrder(id,"Missing animation lead-in");
    }
    s.elapsedMs=elapsed(action,ticks);
    if (state==1 && count<0) return;
    if (std::int64_t(s.elapsedMs)+s.integers[5]<s.durationMs) return;
    if (state==2) return finishOrder(id,COMMAND_SUCCESSFUL);
    if (state!=0 && state!=1) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
    const int next=state==0 && s.integers[4] ? s.integers[4] :
        int(rules.number(0,row,0xffc372e7).value_or(0));
    s.integers[5]=0;
    if (next==1) {
        current->stopMotion(actor);
        return finishOrder(id,COMMAND_SUCCESSFUL);
    }
    const bool enterLoop=state==0 && looping(rules,next);
    if (!start(next,enterLoop?1:2,1.f)) return deferOrder(id,"Missing animation continuation");
}

void Session::advanceAnimation(unsigned id,RunningOrder &action,MotionActor actor)
{
    const auto *step=action.subactions.empty() ? nullptr : &action.subactions.front();
    const campaign::ActionData &data=step ? static_cast<const campaign::ActionData &>(*step) : action.command;
    if (!files.tables || (!action.command.strings.empty() && !action.command.strings.front().empty()))
        return deferOrder(id,"Missing animation tree");
    if (step && (at(data.flags,1) || at(data.flags,2)))
        return deferOrder(id,"Missing animation placement");
    if (at(data.integers,4) || at(data.flags,4)) return advanceTransition(id,action,actor);
    if (action.stage==RunningOrder::Stage::begin) {
        const int row=at(data.integers,0);
        if (row<=0) return finishOrder(id,COMMAND_FAILED_INVALID_DATA);
        const auto other=action.command.type==COMMAND_TYPE_DEATHBLOW && action.manual ?
            appearanceOf(action.command.objects.at(0)) : ~0u;
        const auto resolved=resolveAnimation(actor,unsigned(row),other);
        if (!resolved) return deferOrder(id,"Missing campaign animation");
        if (resolved!=unsigned(row)) ++totals.motionFallbacks;
        const bool loop=looping(*files.tables,int(resolved));
        const int count=at(data.integers,2);
        const auto rate=at(data.floats,3);
        const float seconds=resolved==1 ? 0 : scene().motionDuration(actor,resolved,other)/(rate>0 ? rate : 1.f);
        int length=milliseconds(seconds);
        if (step && at(step->flags,3)) length-=length/5;
        if (step && at(step->flags,0)) length=step->durationMs;
        else if (loop && count>0) {
            if (length>std::numeric_limits<int>::max()/count)
                return deferOrder(id,"Animation repeat overflow");
            length*=count;
        }
        if (resolved==1) current->stopMotion(actor);
        else if (!current->playMotion(actor,resolved,seconds,false,other))
            return deferOrder(id,"Cannot start campaign animation");
        action.playing=int(resolved);
        action.protectedAction=step ? step->uninterruptible : !at(action.command.flags,7);
        action.timing.durationMs=unsigned(std::max(0,length));
        action.stage=RunningOrder::Stage::playing;
        if (loop && count<0) action.stage=RunningOrder::Stage::complete;
    }
    if (action.stage!=RunningOrder::Stage::complete && unsigned(elapsed(action,ticks))>=action.timing.durationMs)
        finishOrder(id,COMMAND_SUCCESSFUL);
}

std::optional<campaign::EffectClip> Session::effectClip(unsigned id,int row,unsigned partner) const
{
    const auto actor=animationActor(id);
    if (!actor || !files.tables || row<=0) return {};
    const auto other=partner!=id && animationActor(partner) ? appearanceOf(partner) : ~0u;
    const auto resolved=resolveAnimation(*actor,unsigned(row),other);
    if (!resolved) return {};
    if (resolved==1) return campaign::EffectClip{0,true,{}};
    const auto seconds=scene().motionDuration(*actor,resolved,other);
    return campaign::EffectClip{milliseconds(seconds),looping(*files.tables,int(resolved)),{}};
}

void Session::advanceEffect(unsigned id,RunningOrder &action,MotionActor actor)
{
    if (!files.effects || !files.tables || !statistics) return deferOrder(id,"Missing campaign effect state");
    if (action.subactions.empty()) action.subactions.push_back(campaign::beginEffect(action.command));
    auto &step=action.subactions.front();
    step.elapsedMs=elapsed(action,ticks);
    const auto ctx=context(id);
    campaign::EffectPlayback info;
    info.appearance=int(ctx.appearance(id));
    info.playing=action.playing;
    info.next=action.playing;
    info.rules=files.tables.get();
    info.effectFlags=campaign::effectFlags(ctx,id);
    info.health=int(statistics->get(ctx,{},id,PROPERTY_DEPLETABLE_HEALTH,PROPERTY_VALUE_CURRENT));
    const auto *top=files.effects->topAnimation(id);
    const auto partner=top ? top->partnerFor(id) : ~0u;
    info.clip=[&](int row) { return effectClip(id,row,partner); };
    auto plan=campaign::resolveEffect(id,step,*files.effects,info);
    std::optional<campaign::AreaEffects> release;
    std::optional<MotionActor> previous;
    unsigned recovery=0;
    if (plan.release) {
        const auto &prior=*plan.release;
        previous=animationActor(prior.partner);
        if (previous) {
            recovery=resolveAnimation(*previous,unsigned(prior.partnerAnimation));
            if (!recovery) return deferOrder(id,"Missing partner recovery animation");
        }
        release=files.rules.scripts.releaseEffectPair(ctx,prior.partner,prior.creator,prior.ability);
    }
    std::vector<campaign::PropertyChange> writes;
    if (plan.zeroHealth)
        statistics->write(ctx,writes,id,PROPERTY_DEPLETABLE_HEALTH,PROPERTY_VALUE_CURRENT,0,false,ctx.immortal(id));
    if (plan.death && posted.size()>=4096) throw campaign::UnsupportedScript("Campaign event queue full");
    if (plan.pause && !current->pauseMotion(actor,*plan.pause))
        return deferOrder(id,"Missing effect pause actor");
    // The PC animation controller follows Anim_base.TransitionTo after
    // each one-shot. Schedule the next pose before the scene advances,
    // without restarting the subaction clock or moving its death event.
    unsigned requested=plan.play ? unsigned(plan.play->animation) : 0;
    // The held track already points at the current pose. Replaying the
    // same row on entry or release would reset the actor's animation.
    if (plan.pause && (*plan.pause || int(requested)==action.playing)) requested=0;
    if (!requested && plan.status==campaign::EffectStage::running && action.playing>1 &&
        scene().motionEnding(actor,unsigned(action.playing))) {
        const auto next=files.tables->number(0,action.playing,0xffc372e7).value_or(0);
        if (next!=~0u && next!=unsigned(action.playing)) requested=next;
    }
    if (requested) {
        const auto other=partner!=id && animationActor(partner) ? appearanceOf(partner) : ~0u;
        const auto row=resolveAnimation(actor,requested,other);
        if (!row) return deferOrder(id,"Missing campaign effect animation");
        if (row==1) current->stopMotion(actor);
        else if (!current->playMotion(actor,row,0,looping(*files.tables,int(row)),other))
            return deferOrder(id,"Cannot start campaign effect");
        action.playing=int(row);
    }
    plan.commit(step,*files.effects);
    if (plan.manual) action.manual=*plan.manual;
    statistics->apply(writes);
    if (plan.death) {
        refreshDeathController(id);
        posted.emplace(ticks+1,campaign::Signal{plan.death->creator,id,std::move(*plan.death),0});
    }
    if (plan.status==campaign::EffectStage::running) action.stage=RunningOrder::Stage::playing;
    else finishOrder(id,plan.status==campaign::EffectStage::complete ? COMMAND_SUCCESSFUL : COMMAND_FAILED);
    if (previous) {
        if (recovery==1) current->stopMotion(*previous);
        else if (!current->playMotion(*previous,recovery))
            throw campaign::UnsupportedScript("Cannot resume prior effect partner");
    }
    // Removal can replace the actor's command queue and invalidate step.
    if (release) dispatch(world::unknown,std::move(*release));
}
} // namespace dao::vita::adventure
