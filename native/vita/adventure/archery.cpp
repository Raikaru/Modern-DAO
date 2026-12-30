#include "session.h"
#include "projectile.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
namespace {
// Rows selected by CSSubActionHandler::QueueAimFireIfSeen. The
// animation tree resolves these into clips for the equipped weapon.
constexpr unsigned aim=0xf9,hold=0xf2,fire=0xf3,withdraw=0xf8;
constexpr unsigned loadArrow=9,releaseArrow=10;
using Stage=RunningOrder::Stage;
using V=campaign::ScriptVector;

unsigned duration(float seconds)
{
    if (!(seconds>0 && seconds<600.f)) throw campaign::UnsupportedScript("Missing ranged animation");
    return unsigned(std::lround(seconds*1000.f));
}

unsigned markers(const Scene &scene,MotionActor actor,unsigned row,unsigned type)
{
    unsigned count=0;
    for (const auto &event : scene.motionEvents(actor,row)) count+=event.type==type;
    return count;
}

// Staff attacks create and release their missile in one fire clip. Only
// accept that path when the authored events are complete and ordered.
bool loadsWhileFiring(const Scene &scene,MotionActor actor)
{
    bool loaded=false,released=false;
    for (const auto &cue : scene.motionEvents(actor,fire)) {
        if (cue.type==loadArrow) {
            if (loaded) return false;
            loaded=true;
        } else if (cue.type==releaseArrow) {
            if (!loaded || released) return false;
            released=true;
        }
    }
    return released;
}

// CCCreature::OnAnimEventProjectileLoad raises the normal cast impact
// when the animation asks to load a missile and the ability has none.
// Bow talents get their projectile from equipment and take a separate path.
bool impactsOnLoad(const campaign::Worksheets &rules,int ability)
{
    return rules.number(1,ability,0x15032bb).value_or(0)==0;
}
} // namespace

void Session::checkBow(MotionActor actor) const
{
    const bool separate=markers(scene(),actor,aim,loadArrow)==1 &&
                        !markers(scene(),actor,fire,loadArrow) &&
                        markers(scene(),actor,fire,releaseArrow)==1 && scene().hasMotion(actor,hold);
    if ((!separate && !loadsWhileFiring(scene(),actor)) || !scene().hasMotion(actor,withdraw))
        throw campaign::UnsupportedScript("Missing ranged attack cues");
}

void Session::checkCastMotion(MotionActor actor,unsigned clip,int ability) const
{
    // The ACT track decides whether an ability strikes in place or
    // launches a projectile. Check cues before the cast can spend mana.
    bool loaded=false,released=false,impact=false;
    for (const auto &cue : scene().motionEvents(actor,clip)) {
        if (cue.type==7) impact=true;
        else if (cue.type==loadArrow) {
            if (loaded) throw campaign::UnsupportedScript("Multiple cast projectiles");
            loaded=true;
        } else if (cue.type==releaseArrow) {
            if (!loaded || released) throw campaign::UnsupportedScript("Unexpected cast release");
            released=true;
        }
    }
    if (impact && !loaded) return;
    if (!released) throw campaign::UnsupportedScript("Missing cast impact or projectile events");
    if (!impactsOnLoad(*files.tables,ability))
        (void)ArrowProfile::forAbility(*files.tables,ability);
}

std::optional<V> Session::aimPoint(unsigned id) const
{
    auto where=location(id);
    const auto actor=animationActor(id);
    if (!where || !actor) return {};
    auto pos=where->position;
    const auto &pack=scene().pack();
    float height=pack.header.height;
    if (actor->role==MotionActor::Role::resident)
        height=pack.population.residents[actor->index].actor.height;
    else if (actor->role==MotionActor::Role::companion) height=scene().followerRecord(actor->index+1).height;
    // The current packed rig does not retain named body hooks. Keep the
    // endpoint inside the live capsule until the hooks are available.
    pos.z+=height*.5f;
    return pos;
}

void Session::releaseHeld(unsigned id,bool interrupted)
{
    const auto *queue=commands.find(id);
    if (!queue || !queue->action) return;
    const auto &order=queue->action->command;
    if (interrupted && files.tables && files.effects &&
        order.type==ScriptConst::COMMAND_TYPE_USE_ABILITY && !order.integers.empty() &&
        order.integers[0]>0 && files.tables->number(1,order.integers[0],0x2b6bdc9f).value_or(0)) {
        // UseAbilityEnd runs even on a script-driven queue replacement.
        // Limit the cleanup to the held visual for this particular spell.
        if (const auto *caster=lookup(id)) {
            auto ctx=context(id);
            ctx.owner=*caster;
            const auto cleanup=files.rules.scripts.interruptConjuration(ctx,order.integers[0]);
            files.effects->applyChanges({},cleanup.removals);
            totals.effectRemovals+=unsigned(cleanup.removals.size());
        }
    }
    if (queue->action->arrow==world::unknown) return;
    const auto it=missiles.find(queue->action->arrow);
    if (it!=missiles.end() && it->second.arrow.phase==Arrow::Phase::held)
        missiles.erase(it);
}

void Session::rangedEvents(unsigned id,MotionActor actor,Input &input,unsigned castAnimation)
{
    auto &action=*commands.actors.at(id).action;
    auto &state=combat.actors.at(id);
    const bool ability=action.command.type==ScriptConst::COMMAND_TYPE_USE_ABILITY;
    const auto target=ability ? action.command.objects.at(0) : state.current.value().target;
    const auto point=aimPoint(target);
    const auto from=aimPoint(id);
    if (!from) return finishOrder(id,ScriptConst::COMMAND_FAILED);
    if (point && id==leaderId()) input.face=std::atan2(point->x-from->x,point->y-from->y);
    auto start=[&](Stage stage,unsigned row,int requestedMs) {
        const auto clip=scene().motionDuration(actor,row);
        const unsigned source=duration(clip);
        const unsigned length=requestedMs>0 ? unsigned(requestedMs) : source;
        if (!current->playMotion(actor,row,float(length)/1000.f))
            throw campaign::UnsupportedScript("Cannot play ranged animation");
        action.playing=int(row);
        action.started=ticks;
        action.stage=stage;
        action.nextCue=0;
        action.timing={length,float(source)/float(length)};
    };
    if (action.stage==Stage::pending) {
        if (!point) return finishOrder(id,ScriptConst::COMMAND_FAILED_TARGET_DESTROYED);
        if (castAnimation) start(Stage::casting,castAnimation,0);
        else if (loadsWhileFiring(scene(),actor)) {
            // AimWait still uses the combat script's delay even when
            // the weapon tree has no distinct aim-loop animation.
            action.stage=Stage::holding;
            action.started=ticks;
            action.timing={unsigned(std::max(0,state.aimLoopMs)),1.f};
        }
        else start(Stage::aiming,aim,state.attackDurationMs);
        ++totals.windups;
    }
    if (action.stage==Stage::holding) {
        if (!action.elapsedMs(ticks,action.timing.durationMs)) return;
        start(Stage::firing,fire,0);
    }

    const auto cues=scene().motionEvents(actor,unsigned(action.playing));
    while (action.nextCue<cues.size()) {
        const auto &cue=cues.first[action.nextCue];
        if (!action.timing.cueDue(ticks-action.started,cue.seconds)) break;
        const bool direct=action.stage==Stage::casting && state.cast &&
                          impactsOnLoad(*files.tables,state.cast->ability);
        if (direct && cue.type==releaseArrow) {
            ++action.nextCue;
            continue;
        }
        if ((cue.type==7 || (direct && cue.type==loadArrow)) &&
            action.stage==Stage::casting && state.cast) {
            // RaiseAbilityImpact retains the cast record for each authored
            // hit. A loaded missile has already taken ownership of it.
            const auto &cast=*state.cast;
            int count=0;
            for (unsigned n=0;n<action.nextCue;++n)
                count+=cues.first[n].type==7 || (direct && cues.first[n].type==loadArrow);
            campaign::AreaEvent impact;
            impact.type=ScriptConst::EVENT_TYPE_ABILITY_CAST_IMPACT;
            impact.script="ability_core";
            impact.creator=id;
            impact.target=cast.target;
            impact.objects={id,cast.item,cast.target};
            impact.integers={cast.ability,cast.result,count};
            if (cue.type==7 && !cue.value().empty())
                impact.integers.push_back(cue.value().find("Left")==0?0:1);
            impact.vectors={cast.location};
            if (posted.size()>=4096) throw campaign::UnsupportedScript("Campaign event queue full");
            posted.emplace(ticks+1,campaign::Signal{id,id,std::move(impact)});
            ++action.nextCue;
            continue;
        }
        if (cue.type==loadArrow && (action.stage==Stage::aiming || action.stage==Stage::casting ||
                                    action.stage==Stage::firing)) {
            if (!point) return finishOrder(id,ScriptConst::COMMAND_FAILED_TARGET_DESTROYED);
            if (ability ? !state.cast : state.hands[0].result==ScriptConst::COMBAT_RESULT_INVALID)
                return finishOrder(id,ScriptConst::COMMAND_FAILED);
            Missile m;
            m.area=states.at(name()).id;
            m.arrow.owner=id;
            if (action.stage==Stage::casting) {
                m.arrow.profile=ArrowProfile::forAbility(*files.tables,state.cast->ability);
            } else {
                const auto read=context(id);
                m.arrow.profile=ArrowProfile::load(read,id,campaign::AttackSetup::load(read,id));
            }
            m.arrow.position=*from;
            m.arrow.destination=*point;
            if (ability) m.arrow.cast=state.cast;
            else m.arrow.record=state.hands[0];
            m.object.type=ScriptConst::OBJECT_TYPE_PROJECTILE;
            m.object.active=true;
            action.arrow=m.object.id=allocate();
            missiles.emplace(action.arrow,std::move(m));
            // The projectile owns the attack record from the load event
            // onward. A later hand reset must not erase a flying arrow.
            if (ability) state.cast.reset();
            else state.hands[0]={};
            ++totals.loadedArrows;
        }
        if (cue.type==releaseArrow && (action.stage==Stage::firing || action.stage==Stage::casting)) {
            auto it=missiles.find(action.arrow);
            if (it==missiles.end()) return finishOrder(id,ScriptConst::COMMAND_FAILED_INVALID_DATA);
            const auto shot=it->first;
            if (const auto &cast=it->second.arrow.cast) {
                campaign::AreaEvent launched;
                launched.type=ScriptConst::EVENT_TYPE_ABILITY_PROJECTILE_LAUNCHED;
                launched.script="ability_core";
                launched.creator=id;
                launched.objects={id};
                launched.integers={cast->ability};
                launched.vectors={cast->location};
                actorEvent(id,std::move(launched));
                // Launch handlers can interrupt the active command.
                auto &queue=commands.actors.at(id);
                if (!queue.action || queue.action->arrow!=shot) return;
                it=missiles.find(shot);
                if (it==missiles.end()) return finishOrder(id,ScriptConst::COMMAND_FAILED);
            }
            auto &firing=*commands.actors.at(id).action;
            auto &arrow=it->second.arrow;
            const auto caster=body(id);
            if (!caster) return finishOrder(id,ScriptConst::COMMAND_FAILED);
            arrow.fire(*from,point.value_or(arrow.destination),caster->radius,visual);
            firing.arrow=world::unknown;
            ++totals.shots;
            if (!arrow.tracking) ++totals.misses;
            if (ability) {
                ++firing.nextCue;
                return;
            }
        }
        ++action.nextCue;
    }

    if (!action.elapsedMs(ticks,action.timing.durationMs)) return;
    switch (action.stage) {
    case Stage::aiming:
        if (action.arrow==world::unknown) return finishOrder(id,ScriptConst::COMMAND_FAILED_INVALID_DATA);
        if (state.aimLoopMs>0) {
            start(Stage::holding,hold,0);
            action.timing.durationMs=unsigned(state.aimLoopMs);
        } else {
            start(Stage::firing,fire,0);
        }
        break;
    case Stage::firing:
        if (action.arrow!=world::unknown) return finishOrder(id,ScriptConst::COMMAND_FAILED_INVALID_DATA);
        start(Stage::withdrawing,withdraw,0);
        break;
    case Stage::casting:
        if (action.arrow!=world::unknown) return finishOrder(id,ScriptConst::COMMAND_FAILED_INVALID_DATA);
        [[fallthrough]];
    case Stage::withdrawing:
        finishOrder(id,ScriptConst::COMMAND_SUCCESSFUL);
        break;
    default: break;
    }
}

void Session::applyProjectiles(campaign::AreaEffects &effects)
{
    // FireHomingProjectile starts in flight. It has a source position and
    // an event receiver, but no weapon animation, scatter roll or caster.
    for (const auto &[id,request] : effects.projectiles) {
        Missile m;
        m.area=states.at(name()).id;
        m.object.id=id;
        m.object.type=ScriptConst::OBJECT_TYPE_PROJECTILE;
        m.object.active=true;
        m.script=request;
        auto &shot=m.arrow;
        shot.profile=ArrowProfile::scripted(*files.tables,request.row);
        shot.owner=request.receiver;
        shot.record.target=request.target;
        shot.position=shot.destination=request.source;
        if (const auto point=location(request.target)) shot.destination=point->position;
        shot.speed=shot.profile.initial;
        shot.phase=Arrow::Phase::flying;
        missiles.emplace(id,std::move(m));
        ++totals.shots;
    }
    for (auto &[id,event] : effects.projectileEvents) {
        auto it=missiles.find(id);
        if (it==missiles.end() || it->second.arrow.phase==Arrow::Phase::arrived) continue;
        auto &m=it->second;
        if (event.type==ScriptConst::EVENT_TYPE_INVALID) {
            m.impact.reset();
            continue;
        }
        const auto receiver=m.arrow.owner;
        event.creator=id;
        m.impact=campaign::Signal{receiver,receiver,std::move(event)};
    }
}

void Session::advanceMissiles()
{
    if (missiles.empty()) return;
    const auto activeArea=states.at(name()).id;
    for (auto it=missiles.begin(); it!=missiles.end();) {
        auto &missile=it->second;
        auto &shot=missile.arrow;
        if (missile.area!=activeArea) {
            // Geometry and receiver IDs belong to the source scene.
            it=missiles.erase(it);
            continue;
        }
        if (shot.phase==Arrow::Phase::flying) {
            const auto from=shot.position;
            auto to=shot.segment(aimPoint(shot.targetId()));
            const Vec3 start{from.x,from.y,from.z};
            const Vec3 path{to.x-from.x,to.y-from.y,to.z-from.z};
            bool blocked=false;
            if (shot.profile.staticCollision && shot.distance>=shot.clearance) {
                if (auto hit=scene().physics().ray(start,path,Arrow::staticMask)) {
                    to={hit->point.x,hit->point.y,hit->point.z};
                    blocked=true;
                }
            }
            shot.advance(to,blocked);
            if (shot.phase==Arrow::Phase::arrived) {
                totals.blockedShots+=blocked;
                if (missile.script && (shot.owner==world::unknown || !lookup(shot.owner))) {
                    it=missiles.erase(it);
                    continue;
                }
                if (posted.size()>=4096) {
                    ++totals.eventErrors;
                    failure="Campaign event queue full";
                    it=missiles.erase(it);
                    continue;
                }
                posted.emplace(ticks+1,missile.impact ? *missile.impact : shot.impact(it->first));
                ++totals.impacts;
            }
        }
        ++it;
    }
}
} // namespace dao::vita::adventure
