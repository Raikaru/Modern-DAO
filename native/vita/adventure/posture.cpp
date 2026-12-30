#include "session.h"
#include "Game/ScriptConstants.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace dao::vita::adventure {
using namespace ScriptConst;

Session::Posture Session::posture(unsigned id) const
{
    const auto found=postures.find(id);
    if (found!=postures.end()) return found->second;
    if (const auto *items=equipmentFor(id)) {
        const auto actor=items->holders.find(id);
        if (actor!=items->holders.end() && actor->second.templateWeaponsDrawn.value_or(false))
            return {{true,true},true};
    }
    return {};
}

campaign::CombatPose Session::combatPose(unsigned id,const campaign::AreaEffects &pending)
{
    campaign::CombatPose pose;
    if (const auto *items=equipmentFor(id)) {
        const auto found=items->holders.find(id);
        if (found!=items->holders.end()) {
            pose.templateWeaponsDrawn=found->second.templateWeaponsDrawn.value_or(false);
            const auto hands=posture(id).hands;
            if (hands.main) pose.weaponsDrawn=hands.drawn(campaign::AttackSetup::load(context(id),id));
        }
    }
    // A handler can clear the current action and then enter combat.
    // Consult its tentative edit without starting the waiting commands.
    const auto *queue=commands.find(id);
    pose.commandRunning=queue && queue->action.has_value();
    if (!pending.commandEdits.empty()) {
        if (!files.tables) throw campaign::UnsupportedScript("Missing command worksheet");
        auto changes=commands.prepare(pending,*files.tables,combat);
        if (const auto it=changes.edited.find(id);it!=changes.edited.end())
            pose.commandRunning=it->second.action.has_value();
    }
    if (const auto actor=animationActor(id)) {
        pose.moving=scene().moving(*actor);
        pose.animationActive=[this,actor=*actor](int row) {
            return row>0 && scene().animationActive(actor,unsigned(row));
        };
    }
    return pose;
}

void Session::updatePostures(const campaign::AreaEffects &effects)
{
    for (const auto &change : effects.combatTransitions) {
        if (!change.combatTrees) continue;
        auto &value=postures.try_emplace(change.actor,posture(change.actor)).first->second;
        value.combatTrees=*change.combatTrees;
    }
    for (const auto &[id,dir] : effects.facings) {
        if (dir.x==0 && dir.y==0) continue;
        const auto actor=animationActor(id);
        if (!actor) continue;
        const auto yaw=std::atan2(dir.x,dir.y);
        switch (actor->role) {
        case MotionActor::Role::hero:
            leaderTurn=yaw;
            break;
        case MotionActor::Role::resident:
            current->setResidentYaw(actor->index,yaw);
            break;
        case MotionActor::Role::companion: {
            const auto slot=actor->index+1;
            auto target=scene().partyFeet(slot);
            target.x+=dir.x;
            target.y+=dir.y;
            current->faceParty(slot,target);
            break;
        }
        }
    }
}

void Session::advanceWeapon(unsigned id,RunningOrder &action,MotionActor actor)
{
    constexpr int wait=0x24, play=0x25, decide=0x30;
    auto &steps=action.subactions;
    if (action.command.type==COMMAND_TYPE_SWITCH_WEAPON_SETS) {
        // Switching only selects another set of already equipped items.
        // Preserve their identities and redraw if the old set was drawn.
        constexpr int change=0x16;
        if (steps.empty()) {
            const bool drawn=posture(id).hands.drawn(campaign::AttackSetup::load(context(id),id));
            steps.resize(drawn ? 2 : 1);
            steps[0].type=change;
            steps[0].uninterruptible=true;
            steps[0].integers=action.command.integers;
            if (drawn) {
                steps[1].type=decide;
                steps[1].uninterruptible=true;
                steps[1].integers={1};
            }
        }
        if (steps.front().type==change) {
            auto *inventory=files.saved && files.saved->inventory ? &*files.saved->inventory :
                            files.createdInventory ? &*files.createdInventory : nullptr;
            if (!inventory || !inventory->holders.count(id)) {
                auto &placed=states.at(name()).equipment;
                inventory=placed ? &*placed : nullptr;
            }
            if (!inventory || !inventory->holders.count(id) || steps.front().integers.empty())
                return deferOrder(id,"Missing weapon set");
            auto &holder=inventory->holders.at(id);
            const auto requested=unsigned(steps.front().integers.front());
            const auto next=requested==~0u ? (holder.activeSet+1)%2 : requested;
            if (next<2 && next!=holder.activeSet) {
                holder.activeSet=next;
                if (!current->setWeaponSet(actor,next)) ++totals.motionFallbacks;
                postures[id].hands={};
                ++totals.weaponChanges;
            }
            steps.erase(steps.begin());
            if (steps.empty()) return finishOrder(id,COMMAND_SUCCESSFUL);
            action.started=ticks;
        }
    } else if (steps.empty()) steps=campaign::beginWeaponAction(action.command);
    if (steps.size()>2 || (steps.size()==2 && (steps.front().type!=wait || steps.back().type!=decide)))
        return deferOrder(id,"Unexpected weapon transition");
    if (steps.front().type==wait) {
        const auto &step=steps.front();
        const int delay=step.integers.empty() ? 0 : step.integers.front();
        const auto remaining=std::max(0,delay)-std::max(0,step.elapsedMs);
        if (remaining>0 && !action.elapsedMs(ticks,unsigned(remaining))) return;
        if (steps.size()!=2) return deferOrder(id,"Missing weapon transition");
        steps.erase(steps.begin());
        action.started=ticks;
    }

    auto &state=postures.try_emplace(id,posture(id)).first->second;
    if (steps.front().type==decide) {
        campaign::WeaponPlayback playback;
        if (const auto *a=combat.find(id)) playback.combatState=a->combatState;
        playback.drawn=state.hands.drawn(campaign::AttackSetup::load(context(id),id));
        playback.drawing=scene().animationActive(actor,108);
        playback.sheathing=scene().animationActive(actor,109);
        playback.hasAnimation=[this,actor](int row) {
            return row>0 && scene().hasMotion(actor,unsigned(row));
        };
        const auto result=campaign::resolveWeaponAction(steps.front(),playback);
        if (result.drawn) state.hands={*result.drawn,*result.drawn};
        if (result.combatTrees) state.combatTrees=*result.combatTrees;
        if (!result.play) return finishOrder(id,COMMAND_SUCCESSFUL);
        action.clearTemporaryTrees=result.clearTemporaryTrees;
        steps.front()=*result.play;
        action.started=ticks;
    }
    const auto &step=steps.front();
    if (step.type!=play || step.integers.empty() || step.integers.front()<=0)
        return deferOrder(id,"Invalid weapon animation");
    const auto row=unsigned(step.integers.front());
    if (action.stage==RunningOrder::Stage::begin) {
        if (step.elapsedMs>0 || step.startDelayMs>0)
            return deferOrder(id,"Cannot resume a partial weapon animation");
        const auto seconds=scene().motionDuration(actor,row);
        if (!(seconds>0) || !current->playMotion(actor,row))
            return deferOrder(id,"Missing weapon animation");
        const auto length=unsigned(std::lround(seconds*1000.));
        action.timing={length-length/5,1.f};
        action.started=ticks;
        action.stage=RunningOrder::Stage::playing;
        action.protectedAction=step.uninterruptible;
    }
    const auto cues=scene().motionEvents(actor,row);
    while (action.nextCue<cues.size() && action.timing.cueDue(ticks-action.started,cues.first[action.nextCue].seconds))
        state.hands.event(cues.first[action.nextCue++].type);
    if (!action.elapsedMs(ticks,action.timing.durationMs)) return;
    if (action.clearTemporaryTrees) state.combatTrees=false;
    finishOrder(id,COMMAND_SUCCESSFUL);
}
} // namespace dao::vita::adventure
