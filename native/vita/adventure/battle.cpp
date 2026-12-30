#include "session.h"
#include "campaign/effect_stage.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace dao::vita::adventure {
using namespace ScriptConst;

campaign::GroupMember Session::membership(const campaign::AreaContext &ctx,unsigned id) const
{
    if (auto it=progression.memberships.find(id); it!=progression.memberships.end()) return it->second;
    return ctx.groupMember(id);
}

std::optional<Session::Target> Session::opponent(const campaign::AreaContext &ctx,
    const campaign::AttackSetup &weapon,unsigned index) const
{
    const auto slot=residents.find(index);
    if (slot==residents.end() || index>=active.objects.size()) return {};
    const auto &o=active.objects.at(index);
    const auto pos=speakerPosition(index);
    if (!pos || o.type!=world::Type::creature) return {};
    const auto id=states.at(name()).ids.at(o.record);
    const auto user=controlled();
    if (id==user || !hostility.hostile(membership(ctx,id),membership(ctx,user)) ||
        !alive(ctx,id).value_or(false)) return {};
    const auto source=body(user);
    if (!source) return {};
    const auto &pack=scene().pack();
    const auto &actor=pack.population.residents[slot->second].actor;
    const auto feet=source->feet;
    const float dx=pos->x-feet.x,dy=pos->y-feet.y,xy=std::hypot(dx,dy);
    const Vec3 start{feet.x,feet.y,feet.z+source->height*.5f};
    const Vec3 ray{dx,dy,pos->z+actor.height*.5f-start.z};
    return Target{index,xy,xy<=weapon.approach(source->radius+actor.radius),
                  scene().interactionVisible(start,ray,o.record,slot->second,source->placement())};
}

std::vector<Session::Target> Session::opponents()
{
    std::vector<Target> targets;
    if (!current || busy() || !inventory() || !files.tables) return targets;
    const unsigned id=controlled();
    const auto ctx=context(id);
    if (!canSelectParty(id) || !alive(ctx,id).value_or(false)) return targets;
    const auto setup=campaign::AttackSetup::load(ctx,id);
    for (const auto &[index,slot] : residents)
        if (auto t=opponent(ctx,setup,index)) targets.push_back(*t);
    std::stable_sort(targets.begin(),targets.end(),[](const Target &a,const Target &b) {
        if (a.visible!=b.visible) return a.visible;
        return a.distance<b.distance;
    });
    return targets;
}

void Session::targetMenu()
{
    choices.clear();
    std::vector<ui::Panel::Choice> rows;
    const auto id=controlled();
    const auto actor=animationActor(id);
    if (!actor) return;
    const auto setup=campaign::AttackSetup::load(context(id),id);
    if (setup.ranged) {
        try {
            checkBow(*actor);
            (void)ArrowProfile::load(context(id),id,setup);
        } catch (const campaign::UnsupportedScript &error) {
            menu=Menu::info;
            panel.openText("Attack",error.what());
            return;
        }
    } else if (!scene().hasMotion(*actor,Motion::attack)) {
        menu=Menu::info;
        panel.openText("Attack","This character has no attack animation in the installed scene.");
        return;
    }
    for (const auto &t : opponents()) {
        char detail[86];
        std::snprintf(detail,sizeof(detail),"%.1f m   /   %s",t.distance,
            !t.visible ? "Line of sight blocked" : t.inReach ? "In reach" : "Approach and attack");
        rows.push_back({displayName(live(t.index),"Opponent"),t.visible,detail});
        choices.push_back(t.index);
    }
    if (choices.empty()) {
        menu=Menu::info;
        panel.openText("Attack","No living hostile targets in the active scene.");
    } else {
        menu=Menu::attackTargets;
        panel.openList("Attack",std::move(rows));
    }
}

bool Session::attack(unsigned index)
{
    if (busy() || paused() || !current || requestedDialog ||
        !inventory() || !files.tables) return false;
    const unsigned id=controlled();
    const auto actor=animationActor(id);
    if (!actor || !canSelectParty(id)) return false;
    const auto ctx=context(id);
    const auto setup=campaign::AttackSetup::load(ctx,id);
    if (!alive(ctx,id).value_or(false) || (campaign::effectFlags(ctx,id)&4)) return false;
    if (setup.ranged) {
        checkBow(*actor);
        (void)ArrowProfile::load(ctx,id,setup);
    } else if (!scene().hasMotion(*actor,Motion::attack)) return false;
    const auto target=opponent(ctx,setup,index);
    if (!target || !target->visible) return false;

    const auto order=campaign::AttackOrder::player(id,live(index));
    // The first event can clear orders or issue an order of its own.
    // Never construct a queue update from the state before this callback.
    actorEvent(id,order.added());
    if (busy() || paused() || requestedDialog) return false;
    auto command=campaign::ActorCommand::attack(order);
    const auto sequence=commands.sequence();
    command.sequence=sequence ? sequence : 1;
    campaign::AreaEffects request;
    request.nextCommandSequence=sequence ? (sequence+1)&0xffffu : 1;
    request.orders.push_back({id,std::move(command),true});
    request.commandEdits.emplace_back(true,0);
    dispatch(world::unknown,std::move(request));
    ++totals.attackOrders;
    actorEvent(id,order.received());
    return true;
}

void Session::swingEvents(unsigned id,MotionActor actor)
{
    auto &action=*commands.actors.at(id).action;
    const auto *state=combat.find(id);
    if (!state || !state->current) throw std::logic_error("No active attack");
    const auto cues=scene().motionEvents(actor,Motion::attack);
    while (action.nextCue<cues.size()) {
        const auto &cue=cues.first[action.nextCue];
        if (!action.timing.cueDue(ticks-action.started,cue.seconds)) break;
        if (cue.type==1) {
            // The hand record, including a miss or a stored effect ID,
            // comes from COMMAND_PENDING. The clip only supplies timing.
            const auto hand=cue.value().find("Left")!=std::string_view::npos ? 1u : 0u;
            if (auto signal=state->impact(hand)) {
                if (posted.size()>=4096) throw campaign::UnsupportedScript("Campaign event queue full");
                posted.emplace(ticks+1,std::move(*signal));
                ++totals.impacts;
                if (actor.role==MotionActor::Role::resident) ++totals.npcImpacts;
            }
        }
        ++action.nextCue;
    }
    if (action.elapsedMs(ticks,action.timing.durationMs)) finishOrder(id,COMMAND_SUCCESSFUL);
}

void Session::advanceAttack(unsigned id,Input &input)
{
    using Stage=RunningOrder::Stage;
    const auto source=body(id);
    if (!source) return finishOrder(id,COMMAND_FAILED);
    auto &queue=commands.actors.at(id);
    auto &action=*queue.action;
    const auto actor=source->rig;
    if (action.stage==Stage::playing) return swingEvents(id,actor);
    if (action.stage==Stage::aiming || action.stage==Stage::holding ||
        action.stage==Stage::firing || action.stage==Stage::withdrawing) return rangedEvents(id,actor,input);
    if (action.stage==Stage::begin) {
        const auto order=campaign::CommandRequest{id,action.command}.attack();
        combat.begin(order);
        if (actor.role==MotionActor::Role::resident) ++totals.npcAttacks;
        action.stage=Stage::approach;
        action.bestGap=std::numeric_limits<float>::infinity();
        action.lastProgress=ticks;
    }
    const auto order=*combat.actors.at(id).current;
    const auto ctx=context(id);
    if (!alive(ctx,id).value_or(false)) return finishOrder(id,COMMAND_FAILED);
    if (campaign::effectFlags(ctx,id)&4) return finishOrder(id,COMMAND_FAILED_DISABLED);
    const auto setup=campaign::AttackSetup::load(ctx,id);
    const auto target=body(order.target);
    if (!target || order.target==id || !alive(ctx,order.target).value_or(false))
        return finishOrder(id,COMMAND_FAILED_TARGET_DESTROYED);
    // Scripted orders have an explicit target. Check the hostility of
    // a player selection again when its turn in the queue arrives.
    if (order.playerIssued && !hostility.hostile(membership(ctx,order.target),membership(ctx,id)))
        return finishOrder(id,COMMAND_FAILED_TARGET_DESTROYED);
    const auto pos=target->feet,feet=source->feet;
    const float distance=std::hypot(pos.x-feet.x,pos.y-feet.y);
    const float radii=source->radius+target->radius;
    const auto bearing=std::atan2(pos.x-feet.x,pos.y-feet.y);
    const auto seconds=scene().motionDuration(actor,Motion::attack);
    if (setup.ranged) {
        checkBow(actor);
        (void)ArrowProfile::load(ctx,id,setup);
    } else if (!(seconds>0)) return deferOrder(id,"Missing attack clip");
    if (action.stage==Stage::approach) {
        if (setup.ranged && !visible(*source,*target)) return finishOrder(id,COMMAND_FAILED_NO_LINE_OF_SIGHT);
        const float gap=distance-setup.approach(radii);
        if (gap>.001f) return approach(id,*source,pos,gap,input);
        if (!setup.ranged && (!campaign::AttackSetup::inStrikingReach(radii,
            {feet.x,feet.y,feet.z},{pos.x,pos.y,pos.z}) ||
            std::abs(pos.z-feet.z)>std::sqrt(3.f)*distance)) return finishOrder(id,COMMAND_FAILED);
        if (!setup.ranged && !visible(*source,*target)) return finishOrder(id,COMMAND_FAILED_NO_LINE_OF_SIGHT);
        if (!turnActor(*source,bearing,input)) return;
        action.stage=Stage::pending;
        action.protectedAction=true;
        if (!order.forcedResult) actorEvent(id,order.pending());
        else if (setup.ranged) combat.actors.at(id).hands[0]={order.forcedResult,order.target,~0u};
        // A script can replace the active action. References to the old
        // command and its hand data are invalid after the event.
        if (!queue.action || queue.action->stage!=Stage::pending || busy() || paused() || requestedDialog) return;
    }
    const auto *state=combat.find(id);
    if (!state || !state->current) return;
    if (setup.ranged) {
        if (!order.forcedResult && state->commandResult!=COMMAND_RESULT_SUCCESS)
            return finishOrder(id,COMMAND_FAILED);
        return rangedEvents(id,actor,input);
    }
    if (!order.forcedResult && !state->swing(setup.style)) return finishOrder(id,COMMAND_FAILED);
    auto &swing=*queue.action;
    swing.timing=SwingTiming::fromClip(unsigned(std::lround(seconds*1000.f)),state->attackDurationMs);
    if (!current->playMotion(actor,Motion::attack,seconds/swing.timing.speed))
        return deferOrder(id,"Attack animation unavailable");
    swing.started=ticks;
    swing.stage=Stage::playing;
    ++totals.windups;
    swingEvents(id,actor);
}
} // namespace dao::vita::adventure
