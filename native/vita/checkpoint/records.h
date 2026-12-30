#pragma once
#include "adventure/session.h"
#include <type_traits>

namespace dao::vita::adventure::checkpoint {
namespace c = campaign;

// Both the state digest and the optional area checkpoint visit the same
// fields. Keep wire-format exceptions (legacy stats, map counts and save
// metadata) in the respective visitors.
template<class Archive,bool Mutable>
class Records {
    template<class T> using Record=std::conditional_t<Mutable,T,const T>;
    Archive &archive() { return static_cast<Archive &>(*this); }
protected:
    void put(Record<Vec3> &v) { archive().fields(v.x,v.y,v.z); }
    void put(Record<c::ScriptVector> &v) { archive().fields(v.x,v.y,v.z); }
    void put(Record<c::ScriptLocation> &v) { archive().fields(v.area,v.position,v.orientation,v.orientationKnown); }
    void put(Record<c::Locals> &v) { archive().fields(v.integers,v.strings,v.resources,v.objects,v.reals); }
    void put(Record<c::ScriptObject> &v) { archive().fields(v.id,v.tag,v.type,v.active,v.locals); }
    void put(Record<c::EffectEngineData> &v) { archive().fields(v.integers,v.flags,v.floats); }
    void put(Record<c::ScriptEffect> &v)
    {
        archive().fields(v.id,v.creator,v.type,v.durationType,v.durationMs,v.elapsedMs,v.animation,
               v.animationPriority,v.flags,v.ability,v.invalid,v.integers,v.floats,
               v.objects,v.strings);
        if (archive().extended()) archive().fields(v.vectors);
        archive().fields(v.engine);
    }
    void put(Record<c::Signal> &v)
    {
        auto &e=v.event;
        archive().fields(v.source,v.recipient,v.delay,e.type,e.creator,e.integers,e.target,e.objects,
               e.strings,e.script,e.attachedEffect,e.floats,e.vectors);
        if (archive().extended()) archive().fields(e.flags);
    }
    void put(Record<c::GroupMember> &v) { archive().fields(v.group,v.overrideSet,v.overrideValue); }
    void put(Record<c::TeamMember> &v) { archive().fields(v.object,v.type,v.team); }
    void put(Record<c::PoolMember> &v)
    {
        archive().fields(v.id,v.tag,v.followerState,v.active,v.summoned,v.membership,v.charType,
               v.substate,v.locked,v.followLeader,v.nonPartyFollower);
    }
    void put(Record<c::Property> &v) { archive().fields(v.id,v.base,v.modifier,v.current,v.total); }
    void put(Record<c::PropertyValues> &v) { archive().fields(v.base,v.modifier,v.current); }
    void put(Record<c::CreationState::Quickslot> &v) { archive().fields(v.ability,v.tag,v.resource); }
    void action(Record<c::ActionData> &v)
    {
        archive().fields(v.integers,v.flags,v.floats,v.objects,v.vectors,v.strings);
    }
    void put(Record<c::ActorCommand> &v)
    {
        archive().fields(v.type,v.sequence,v.playerIssued,v.isStatic,v.signalComplete);
        action(v);
    }
    void put(Record<c::SavedSubAction> &v)
    {
        archive().fields(v.type,v.uninterruptible,v.interruptable,v.elapsedMs,v.lastTimeIndex,
               v.durationMs,v.startDelayMs);
        action(v);
    }
    void put(Record<c::SavedOrders> &v) { archive().fields(v.current,v.pending,v.subactions); }
    void put(Record<RunningOrder> &v)
    {
        archive().fields(v.command,v.started,v.protectedAction,v.stage,v.nextCue,v.timing.durationMs,
               v.timing.speed,v.bestGap,v.speed,v.moving,v.run,v.nearTarget,v.lastProgress,
               v.playing,v.manual,v.clearTemporaryTrees,v.elapsedOffset,v.arrow,v.subactions,v.suspended);
    }
    void put(Record<ActorOrders> &v) { archive().fields(v.waiting,v.action,v.previous); }
    void put(Record<c::AttackOrder> &v) { archive().fields(v.attacker,v.target,v.forcedResult,v.playerIssued); }
    void put(Record<c::AttackHand> &v) { archive().fields(v.result,v.target,v.effectId); }
    void put(Record<c::ThreatEntry> &v) { archive().fields(v.enemy,v.amount,v.proximity); }
    void put(Record<c::Cooldown> &v) { archive().fields(v.ability,v.tag,v.duration,v.remaining); }
    void put(Record<c::CastRecord> &v) { archive().fields(v.ability,v.result,v.targetHook,v.target,v.item,v.location); }
    void put(Record<c::AttackState> &v)
    {
        archive().fields(v.actor,v.target,v.current,v.previous,v.commandResult,v.attackDurationMs,
               v.aimLoopMs,v.hands,v.impacts,v.threat.entries,v.combatState,v.gore,v.cooldowns);
        if (archive().extended()) archive().fields(v.cast);
    }
    void put(Record<Arrow> &v)
    {
        auto &p=v.profile;
        archive().fields(p.ammunition,p.row,p.initial,p.acceleration,p.minimum,p.maximum,p.staticCollision,
               v.record);
        if (archive().extended()) archive().fields(v.cast);
        archive().fields(v.owner,v.speed,v.distance,v.clearance,v.position,v.direction,v.destination,
               v.phase,v.tracking);
    }
    void put(Record<c::ItemTraits> &v) { archive().fields(v.unique,v.stealable,v.materialProgression,v.hasRunes); }
    void put(Record<c::InventoryGrouping> &v) { archive().fields(v.irremovable,v.infinite,v.properties); }
    void put(Record<c::InventoryItem::Price> &v) { archive().fields(v.base,v.current); }
    void put(Record<c::InventoryItem> &v)
    {
        archive().fields(v.id,v.tag,v.resource,v.nameId,v.nameOverride,v.base,v.stack,v.maximum,v.ability,
               v.material,v.plot,v.damaged,v.droppable,v.indestructible,v.traits,v.grouping,v.price);
    }
    void put(Record<c::WornItem> &v) { archive().fields(v.id,v.slot,v.set); }
    void put(Record<c::TacticEntry> &v)
    {
        archive().fields(v.enabled,v.target,v.condition,v.command,v.parameter,v.targetObject,
               v.conditionObject,v.itemTag);
    }
    void put(Record<c::SavedTactics> &v) { archive().fields(v.enabled,v.entries,v.presetIds,v.preset); }
    void put(Record<c::RoamState> &v) { archive().fields(v.center,v.radius,v.timerMs,v.returning); }
    void put(Record<c::ItemHolder> &v)
    {
        archive().fields(v.type,v.shared,v.activeSet,v.equipped,v.backpack,v.plot,v.capacity,v.eventScript,
               v.disabledEvents,v.orientation,v.combatantType,v.rank,v.classRanks,v.orders,
               v.nameId,v.nameOverride,v.plotObject,v.packageAI,v.gore,v.tactics,v.templateWeaponsDrawn);
        if (archive().extended())
            archive().fields(v.noPermanentDeath,v.controllable,v.itemsScaled,v.statue,v.roam,v.treasureCategory,v.pooledCreature,v.money,v.bodyBagId);
    }
    void put(Record<c::FollowerApproval> &v) { archive().fields(v.level,v.description,v.literal); }
    void put(Record<c::LevelState> &v) { archive().fields(v.autoLevel,v.canLevelUp,v.notification); }
    void put(Record<c::TravelState::Location> &v)
    {
        archive().fields(v.map,v.area,v.state,v.lastState,v.activatedOnce,v.recent);
    }
    void put(Record<c::TravelState::ActiveMap> &v) { archive().fields(v.pins,v.player); }
    void put(Record<c::TravelState> &v)
    {
        archive().fields(v.maps,v.locations,v.primary,v.secondary,v.gui,v.travelStatus,v.visible);
    }
    void put(Record<c::MinimapLink> &v) { archive().fields(v.first,v.second); }
    void put(Record<c::PopupRequest> &v)
    {
        archive().fields(v.message,v.row,v.inputText,v.object,v.buttons,v.showInputBox,v.hasCallbacks);
    }
    void put(Record<c::LoadHint> &v) { archive().fields(v.id,v.table); }
    void put(Record<c::DialogAction> &v) { archive().fields(v.script,v.plot,v.parameter,v.flag,v.value); }
    void put(Record<c::DialogRequest> &v) { archive().fields(v.speaker,v.target,v.graph); }
};
} // namespace dao::vita::adventure::checkpoint
