#include "session.h"
#include "campaign/effect_stage.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace dao::vita::adventure {
namespace {
using namespace ScriptConst;

float scalar(const campaign::Worksheets &tables,int sheet,int row,unsigned column)
{
    const auto bits=tables.number(sheet,row,column).value_or(0);
    float value;
    static_assert(sizeof(value)==sizeof(bits));
    std::memcpy(&value,&bits,sizeof(value));
    if (!std::isfinite(value)) throw campaign::UnsupportedScript("Invalid ability property");
    return value;
}

} // namespace

void Session::advanceAbility(unsigned id,Input &input)
{
    using Stage=RunningOrder::Stage;
    auto &queue=commands.actors.at(id);
    auto &action=*queue.action;
    const auto &order=action.command;
    if (order.integers.empty() || order.objects.empty() || order.vectors.empty() ||
        !files.tables || !statistics) return deferOrder(id,"Missing ability order data");
    const int ability=order.integers.front();
    const unsigned target=order.objects.front();
    const auto ctx=context(id);
    if (!alive(ctx,id).value_or(false)) return finishOrder(id,COMMAND_FAILED);
    const auto &rules=*files.tables;
    const auto cell=[&](unsigned column) { return rules.number(1,ability,column); };
    const auto type=cell(0xe1a8f4ea), targets=cell(0x0f642429), range=cell(0x81f2a384);
    if (!ability || !type || *type>4 || !targets || !range) return finishOrder(id,COMMAND_FAILED);
    if (*type==4) return deferOrder(id,"Item ability requires a reserved item");
    const unsigned mask=4u<<*type;
    const unsigned flags=campaign::effectFlags(ctx,id);
    const auto source=body(id);
    if (!source) return finishOrder(id,COMMAND_FAILED);
    const unsigned clip=cell(0xf95409f5).value_or(0);
    const bool launcher=(cell(0xd97c90c5).value_or(0)&1)!=0;
    if (action.stage==Stage::begin) {
        const auto *caster=actor(id);
        auto active=[caster](int row) {
            if (!caster || !caster->activeModals) return false;
            const auto &list=*caster->activeModals;
            return std::find(list.begin(),list.end(),row)!=list.end();
        };
        if (!active(ability)) {
            if (flags&(mask|0x80u)) return finishOrder(id,COMMAND_FAILED_DISABLED);
            const auto cost=scalar(rules,1,ability,0xf03d763e);
            if (cost>0 && !active(0x29cc)) {
                const auto fatigue=statistics->get(ctx,{},id,41,PROPERTY_VALUE_MODIFIER);
                const auto mana=statistics->get(ctx,{},id,PROPERTY_DEPLETABLE_MANA_STAMINA,
                                                PROPERTY_VALUE_CURRENT);
                if (mana<cost*(1.f+.01f*fatigue)) return finishOrder(id,COMMAND_FAILED);
            }
            if (!campaign::canUseConditionedAbility(ctx,id,ability))
                return finishOrder(id,COMMAND_FAILED);
            const auto *state=combat.find(id);
            if (state && state->remainingCooldown(ability,{})>0)
                return finishOrder(id,COMMAND_FAILED);
        }
        if (clip && launcher) return deferOrder(id,"Combined cast and bow animation");
        if (clip) checkCastMotion(source->rig,clip,ability);
        if (launcher) checkBow(source->rig);
        action.stage=Stage::approach;
        action.bestGap=std::numeric_limits<float>::infinity();
        action.lastProgress=ticks;
    }
    if (action.stage==Stage::aiming || action.stage==Stage::holding ||
        action.stage==Stage::firing || action.stage==Stage::withdrawing || action.stage==Stage::casting)
        return rangedEvents(id,source->rig,input);
    if (action.stage==Stage::approach) {
        auto point=order.vectors.front();
        if (target==id) {
            if (!(*targets&1)) return finishOrder(id,COMMAND_FAILED);
            point={source->feet.x,source->feet.y,source->feet.z};
        } else {
            float radius=source->radius;
            if (target==world::unknown) {
                if (!(*targets&0x20)) return finishOrder(id,COMMAND_FAILED);
            } else {
                const auto other=body(target);
                if (!other) return finishOrder(id,COMMAND_FAILED_TARGET_DESTROYED);
                const bool hostile=hostility.hostile(membership(ctx,target),membership(ctx,id));
                const unsigned allowed=alive(ctx,target).value_or(false) ? (hostile ? 4u : 2u) : 0x40u;
                if (!(*targets&allowed)) return finishOrder(id,COMMAND_FAILED);
                point={other->feet.x,other->feet.y,other->feet.z};
                radius+=other->radius;
            }
            const float reach=*range ? std::min(60.f,scalar(rules,0x86,int(*range),0x45bd822c)) : .25f;
            const auto dx=point.x-source->feet.x,dy=point.y-source->feet.y;
            const float gap=std::hypot(dx,dy)-radius-reach;
            if (gap>.001f && !(flags&1))
                return approach(id,*source,{point.x,point.y,point.z},gap,input);
            if (!(flags&2) && (dx || dy) && !turnActor(*source,std::atan2(dx,dy),input)) return;
        }
        auto &state=combat.actors[id];
        state.actor=id;
        if (target!=id) state.target=target;
        state.attackDurationMs=state.aimLoopMs=0;
        state.commandResult=COMMAND_RESULT_INVALID;
        state.cast.reset();
        campaign::AreaEvent event;
        event.type=EVENT_TYPE_COMMAND_PENDING;
        event.creator=id;
        event.integers={COMMAND_TYPE_USE_ABILITY,ability};
        event.objects={id,target,world::unknown};
        event.vectors={point};
        action.stage=Stage::pending;
        action.protectedAction=true;
        actorEvent(id,std::move(event));
        // Event scripts can replace the queue and invalidate the order.
        return;
    }
    if (action.stage==Stage::pending || action.stage==Stage::conjuring) {
        const auto *state=combat.find(id);
        if (!state || state->commandResult!=COMMAND_RESULT_SUCCESS)
            return finishOrder(id,COMMAND_FAILED);
        if (flags&mask) return finishOrder(id,COMMAND_FAILED_DISABLED);
        const auto lead=cell(0x9abeaef1).value_or(0);
        if (lead) {
            const unsigned next=rules.number(0,int(lead),0xffc372e7).value_or(0);
            const bool loop=next && (rules.number(0,int(next),0x12a02374).value_or(0)&1);
            if (action.stage==Stage::pending) {
                const auto length=[&](unsigned row) {
                    const float seconds=scene().motionDuration(source->rig,row);
                    if (!(seconds>0 && seconds<600.f))
                        throw campaign::UnsupportedScript("Missing conjuration animation");
                    return unsigned(std::lround(seconds*1000.f));
                };
                const int speed=int(cell(0x07f4f006).value_or(0));
                const int count=loop ? int(rules.number(0x87,speed,0x07f4f006).value_or(0)) : 0;
                const auto leadMs=length(lead);
                const auto ms=conjurationMs(leadMs,loop ? length(next) : 0,count,
                                            order.floats.empty() ? 0.f : order.floats[0]);
                const int visualId=int(cell(0x2b6bdc9f).value_or(0));
                std::optional<campaign::AreaEffects> effects;
                if (visualId>0) {
                    auto owner=ctx;
                    owner.owner=*lookup(id);
                    effects=files.rules.scripts.conjuration(owner,ability,visualId,int(ms));
                }
                if (ms && !current->playMotion(source->rig,lead,float(leadMs)/1000.f))
                    return deferOrder(id,"Cannot play conjuration");
                action.playing=int(lead);
                action.stage=Stage::conjuring;
                action.started=ticks;
                action.timing={ms,1.f};
                if (effects) {
                    const unsigned effect=effects->applications.at(0).effect.id;
                    dispatch(world::unknown,std::move(*effects));
                    files.effects->startHeldVisual(id,effect);
                }
                if (ms) return;
            } else if (!action.elapsedMs(ticks,action.timing.durationMs)) {
                if (loop && action.playing==int(lead) && scene().motionEnding(source->rig,lead)) {
                    if (!current->playMotion(source->rig,next,scene().motionDuration(source->rig,next),true))
                        return deferOrder(id,"Cannot loop conjuration");
                    action.playing=int(next);
                }
                return;
            }
        }
        // A moving opponent may have left melee range during conjuration.
        if (!*range && target!=id && target!=world::unknown) {
            const auto other=body(target);
            if (!other) return finishOrder(id,COMMAND_FAILED_TARGET_DESTROYED);
            const auto a=source->feet,b=other->feet;
            if (!campaign::AttackSetup::load(ctx,id).inStrikingReach(
                    source->radius+other->radius,{a.x,a.y,a.z},{b.x,b.y,b.z}))
                return finishOrder(id,COMMAND_FAILED);
        }
        campaign::AreaEvent event;
        event.type=EVENT_TYPE_ABILITY_CAST_START;
        event.script="ability_core";
        event.integers={ability};
        event.objects={id,world::unknown,target};
        commands.actors.at(id).action->stage=Stage::playing;
        actorEvent(id,std::move(event));
        return;
    }
    const auto *state=combat.find(id);
    if (!state || !state->cast || state->cast->ability!=ability)
        return deferOrder(id,"Missing cast result");
    // QueueAimFireIfSeen uses the normal bow cues, carrying the cast
    // instead of a hand attack. Only the projectile can raise impact.
    if (launcher || clip) {
        const auto other=body(target);
        if (!other || !visible(*source,*other)) return finishOrder(id,COMMAND_FAILED_NO_LINE_OF_SIGHT);
        action.stage=Stage::pending;
        return rangedEvents(id,source->rig,input,clip);
    }
    const auto &cast=*state->cast;
    campaign::AreaEvent impact;
    impact.type=EVENT_TYPE_ABILITY_CAST_IMPACT;
    impact.script="ability_core";
    impact.creator=impact.target=id;
    impact.objects={id,cast.item,cast.target};
    impact.integers={ability,cast.result};
    impact.vectors={cast.location};
    if (posted.size()>=4096) throw campaign::UnsupportedScript("Campaign event queue full");
    posted.emplace(ticks+1,campaign::Signal{id,id,std::move(impact)});
    finishOrder(id,COMMAND_SUCCESSFUL);
}
} // namespace dao::vita::adventure
