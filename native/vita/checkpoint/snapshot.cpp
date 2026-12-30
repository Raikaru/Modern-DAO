#include "snapshot.h"
#include "journal.h"
#include "adventure/session.h"

#include <stdexcept>
#include <type_traits>

namespace dao::vita::adventure::checkpoint {
namespace {
namespace c = campaign;

// Replay checksums are independent of ABI, allocation order and object
// addresses. Stream fields directly into the CRC to keep scratch small.
// Every variable sequence has a count and every nullable value a tag.
class StateDigest {
    Digest digest;
    const bool modern;
    const unsigned legacyHero;
    bool legacyStats{};

    template<class T, std::enable_if_t<std::is_integral_v<T> || std::is_enum_v<T>, int> = 0>
    void put(T v)
    {
        digest.word(static_cast<unsigned>(v));
        if constexpr (sizeof(T) > 4) digest.word(std::uint64_t(v) >> 32);
    }
    void put(float v) { digest.scalar(v); }
    void put(const std::string &v) { digest.text(v); }
    template<class T> void put(const std::optional<T> &v) { nullable(v); }
    template<class T> void put(const std::shared_ptr<T> &v) { nullable(v); }
    template<class A, class B> void put(const std::pair<A,B> &v) { fields(v.first,v.second); }
    template<class T, std::size_t N> void put(const std::array<T,N> &v) { sequence(v); }
    template<class T> void put(const std::vector<T> &v) { sequence(v); }
    template<class T> void put(const std::deque<T> &v) { sequence(v); }
    template<class T> void put(const std::set<T> &v) { sequence(v); }
    template<class K, class V, class Less> void put(const std::map<K,V,Less> &v) { sequence(v); }
    template<class T> void nullable(const T &v)
    {
        put(bool(v));
        if (v) put(*v);
    }
    template<class T> void sequence(const T &v)
    {
        put(unsigned(v.size()));
        for (const auto &item : v) put(item);
    }
    void put(Vec3 v) { fields(v.x,v.y,v.z); }
    void put(c::ScriptVector v) { fields(v.x,v.y,v.z); }
    void put(const c::ScriptLocation &v) { fields(v.area,v.position,v.orientation,v.orientationKnown); }
    void put(const c::Locals &v) { fields(v.integers,v.strings,v.resources,v.objects,v.reals); }
    void put(const c::ScriptObject &v) { fields(v.id,v.tag,v.type,v.active,v.locals); }
    void put(const c::EffectEngineData &v) { fields(v.integers,v.flags,v.floats); }
    void put(const c::ScriptEffect &v)
    {
        fields(v.id,v.creator,v.type,v.durationType,v.durationMs,v.elapsedMs,v.animation,
               v.animationPriority,v.flags,v.ability,v.invalid,v.integers,v.floats,
               v.objects,v.strings);
        if (modern) put(v.vectors);
        put(v.engine);
    }
    void put(const c::ActiveEffects &v)
    {
        fields(v.module,v.area,v.nextId,v.byOwner,unsigned(v.pendingCounts().size()));
        for (const auto &[id,start] : v.pendingCounts()) fields(id,unsigned(start));
    }
    void put(const c::Signal &v)
    {
        const auto &e=v.event;
        fields(v.source,v.recipient,v.delay,e.type,e.creator,e.integers,e.target,e.objects,
               e.strings,e.script,e.attachedEffect,e.floats,e.vectors);
        if (modern) put(e.flags);
    }
    void put(const c::GroupMember &v) { fields(v.group,v.overrideSet,v.overrideValue); }
    void put(const c::TeamMember &v) { fields(v.object,v.type,v.team); }
    void put(const c::PoolMember &v)
    {
        fields(v.id,v.tag,v.followerState,v.active,v.summoned,v.membership,v.charType,
               v.substate,v.locked,v.followLeader,v.nonPartyFollower);
    }
    void put(const c::Property &v) { fields(v.id,v.base,v.modifier,v.current,v.total); }
    void put(const c::PropertyValues &v) { fields(v.base,v.modifier,v.current); }
    void put(const c::SavedStat &v)
    {
        // Revision 1 copied only the first five fields from creation.
        // Imported creatures already included their original recovery rates.
        fields(v.list,v.id,v.base,v.modifier,v.current,legacyStats?0:v.regen,legacyStats?0:v.combatRegen);
    }
    void put(const c::Actor &v)
    {
        legacyStats=!modern && v.id==legacyHero;
        fields(v.id,v.tag,v.race,v.followerState,v.active,v.abilities,v.properties,v.activeModals,
               v.saved,v.position,v.gender,v.stealth,v.team,v.autoLevel,v.immortal,v.canLevelUp,
               v.appearance,v.resource,v.conversation);
        legacyStats=false;
    }
    void put(const c::Snapshot &v)
    {
        fields(v.party,v.pool,v.leader,v.controlled,v.reserve,v.money,v.area,v.moduleId,
               v.areaId,v.partyId,v.autoLevelDefault);
    }
    void put(const c::CreationState::Quickslot &v) { fields(v.ability,v.tag,v.resource); }
    void put(const creation::Profile &v)
    {
        const auto &id=v.identity;
        fields(id.race,id.gender,id.classId,id.background,id.name,id.preset,id.soundset,
               v.soundSet,v.tacticPreset,v.presetIds,v.quickslots);
    }

    void action(const c::ActionData &v)
    {
        fields(v.integers,v.flags,v.floats,v.objects,v.vectors,v.strings);
    }
    void put(const c::ActorCommand &v)
    {
        fields(v.type,v.sequence,v.playerIssued,v.isStatic,v.signalComplete);
        action(v);
    }
    void put(const c::SavedSubAction &v)
    {
        fields(v.type,v.uninterruptible,v.interruptable,v.elapsedMs,v.lastTimeIndex,
               v.durationMs,v.startDelayMs);
        action(v);
    }
    void put(const c::SavedOrders &v) { fields(v.current,v.pending,v.subactions); }
    void put(const RunningOrder &v)
    {
        fields(v.command,v.started,v.protectedAction,v.stage,v.nextCue,v.timing.durationMs,
               v.timing.speed,v.bestGap,v.speed,v.moving,v.run,v.nearTarget,v.lastProgress,
               v.playing,v.manual,v.clearTemporaryTrees,v.elapsedOffset,v.arrow,v.subactions,v.suspended);
    }
    void put(const ActorOrders &v) { fields(v.waiting,v.action,v.previous); }
    void put(const c::AttackOrder &v) { fields(v.attacker,v.target,v.forcedResult,v.playerIssued); }
    void put(const c::AttackHand &v) { fields(v.result,v.target,v.effectId); }
    void put(const c::ThreatEntry &v) { fields(v.enemy,v.amount,v.proximity); }
    void put(const c::Cooldown &v) { fields(v.ability,v.tag,v.duration,v.remaining); }
    void put(const c::CastRecord &v) { fields(v.ability,v.result,v.targetHook,v.target,v.item,v.location); }
    void put(const c::AttackState &v)
    {
        fields(v.actor,v.target,v.current,v.previous,v.commandResult,v.attackDurationMs,
               v.aimLoopMs,v.hands,v.impacts,v.threat.entries,v.combatState,v.gore,v.cooldowns);
        if (modern) put(v.cast);
    }
    void put(const Arrow &v)
    {
        const auto &p=v.profile;
        fields(p.ammunition,p.row,p.initial,p.acceleration,p.minimum,p.maximum,p.staticCollision,
               v.record);
        if (modern) put(v.cast);
        fields(v.owner,v.speed,v.distance,v.clearance,v.position,v.direction,v.destination,
               v.phase,v.tracking);
    }

    void put(const c::ItemTraits &v) { fields(v.unique,v.stealable,v.materialProgression,v.hasRunes); }
    void put(const c::InventoryGrouping &v) { fields(v.irremovable,v.infinite,v.properties); }
    void put(const c::InventoryItem::Price &v) { fields(v.base,v.current); }
    void put(const c::InventoryItem &v)
    {
        fields(v.id,v.tag,v.resource,v.nameId,v.nameOverride,v.base,v.stack,v.maximum,v.ability,
               v.material,v.plot,v.damaged,v.droppable,v.indestructible,v.traits,v.grouping,v.price);
    }
    void put(const c::WornItem &v) { fields(v.id,v.slot,v.set); }
    void put(const c::TacticEntry &v)
    {
        fields(v.enabled,v.target,v.condition,v.command,v.parameter,v.targetObject,
               v.conditionObject,v.itemTag);
    }
    void put(const c::SavedTactics &v) { fields(v.enabled,v.entries,v.presetIds,v.preset); }
    void put(const c::RoamState &v) { fields(v.center,v.radius,v.timerMs,v.returning); }
    void put(const c::ItemHolder &v)
    {
        fields(v.type,v.shared,v.activeSet,v.equipped,v.backpack,v.plot,v.capacity,v.eventScript,
               v.disabledEvents,v.orientation,v.combatantType,v.rank,v.classRanks,v.orders,
               v.nameId,v.nameOverride,v.plotObject,v.packageAI,v.gore,v.tactics,v.templateWeaponsDrawn);
        if (modern)
            fields(v.noPermanentDeath,v.controllable,v.itemsScaled,v.statue,v.roam,v.treasureCategory,v.pooledCreature,v.money,v.bodyBagId);
    }
    void put(const c::FollowerApproval &v) { fields(v.level,v.description,v.literal); }
    void put(const c::Inventory &v)
    {
        fields(v.module,v.area,v.party,v.holders,v.items,v.templateActors);
        if (modern && !v.approvals.empty()) fields(v.approvals);
    }

    void put(const c::LevelState &v) { fields(v.autoLevel,v.canLevelUp,v.notification); }
    void put(const c::Progression &v)
    {
        const auto &t=v.training;
        fields(v.levels,v.memberships,v.quickslots);
        if (modern) {
            if (!v.approvalChanges.empty()) fields(v.approvalChanges);
            if (!v.story.empty()) {
                fields(unsigned(v.story.size()));
                for (const auto &event : v.story) fields(event.id,event.playSeconds);
            }
            fields(v.exploredAreas,v.lookAtEnabled,unsigned(v.achievements.size()));
            for (const auto &[id,a] : v.achievements) fields(id,a.count,a.unlocked);
        }
        fields(t.showTutorials,t.completed,t.mode,t.step,t.waitEvent,t.waitArgument);
    }
    void put(const c::TravelState::Location &v)
    {
        fields(v.map,v.area,v.state,v.lastState,v.activatedOnce,v.recent);
    }
    void put(const c::TravelState::ActiveMap &v) { fields(v.pins,v.player); }
    void put(const c::TravelState &v)
    {
        fields(v.maps,v.locations,v.primary,v.secondary,v.gui,v.travelStatus,v.visible);
    }
    void put(const c::MinimapLink &v) { fields(v.first,v.second); }
    void put(const c::PopupRequest &v)
    {
        fields(v.message,v.row,v.inputText,v.object,v.buttons,v.showInputBox,v.hasCallbacks);
    }
    void put(const c::LoadHint &v) { fields(v.id,v.table); }
    void put(const c::DialogAction &v) { fields(v.script,v.plot,v.parameter,v.flag,v.value); }
    void put(const c::Dialog &v)
    {
        // Content identity already pins the bank. Include links and IDs to
        // distinguish which graph is active without loading localized text.
        fields(v.voiceBank,v.end,v.starts,unsigned(v.lines.size()));
        for (const auto &line : v.lines)
            fields(line.text,line.speaker,line.listener,line.condition,line.action,line.children);
    }
    void put(const c::DialogRequest &v) { fields(v.speaker,v.target,v.graph); }
    void put(const c::Conversation &v)
    {
        fields(v.graph(),v.begun(),v.ended(),v.ambient(),v.waitsForInput(),v.current(),
               v.choices(),v.used(),v.emptyReply(),v.passed());
    }

public:
    StateDigest(bool extended,unsigned hero) : modern(extended),legacyHero(hero) {}
    template<class... T> void fields(const T &...values) { (put(values), ...); }
    std::uint32_t value() const { return digest.value(); }

    void scene(const Scene &v)
    {
        // These clip gates are read by combat and weapon commands. Meshes,
        // frame interpolation and sampled animation times are presentation.
        auto motion=[&](MotionActor actor) {
            put(v.moving(actor));
            for (unsigned row : {100u,101u,108u,109u}) put(v.animationActive(actor,row));
        };
        fields(v.heading(),v.partySize());
        for (unsigned slot=0; slot<v.partySize(); ++slot) {
            fields(v.partyFeet(slot),v.partyYaw(slot),v.partyResident(slot));
            motion(MotionActor::party(slot));
        }
        if (v.hasCompanion()) put(v.companion().waiting());
        const auto count=v.pack().population.count;
        put(count);
        for (unsigned slot=0; slot<count; ++slot) {
            fields(v.residentFeet(slot),v.residentYaw(slot));
            motion(MotionActor::resident(slot));
        }
    }
};
} // namespace

std::uint32_t snapshot(const Session &s,unsigned revision)
{
    if (s.busy() || !s.current || s.opening)
        throw std::logic_error("Campaign checkpoint needs a committed playable area");
    if (revision!=1 && revision!=simulationRevision)
        throw std::invalid_argument("Unknown simulation revision");
    const bool modern=revision!=1;
    StateDigest d(modern,s.profile?s.leaderId():~0u);
    // 'visual' also supplies the combat random stream and arrow trajectories.
    d.fields(s.name(),s.ticks,s.random.state,s.visual.state,s.floatSeed,s.playerId,
             s.nextId,s.nextEffectId,s.reserved,s.profile,s.files.party);
    // Preserve existing checkpoint digests until a move-away order first
    // consumes this independent random stream.
    if (modern && s.awaySeed) d.fields(s.awaySeed);
    d.fields(s.selection,s.packages,s.changedScripts);
    if (modern) d.fields(s.spawned,s.weaponTrails);
    d.fields(s.aiLevels,s.decayMs);
    if (modern) d.fields(s.regenerationMs);
    d.fields(unsigned(s.heartbeats.size()));
    for (const auto &[id,h] : s.heartbeats) d.fields(id,h.period,h.elapsed);
    const auto *inventory=s.inventory();
    d.fields(bool(inventory));
    if (inventory) d.fields(*inventory);
    d.fields(s.files.effects,s.statistics.has_value());
    if (s.statistics) d.fields(s.statistics->overrides(),s.statistics->templateIds());

    // Include the persisted areas, not the lookup cache populated on demand.
    d.fields(s.module,s.persistent,s.partyInteraction,s.instances,s.partyPlacements,
             s.residents,s.tags.entries(),unsigned(s.states.size()));
    for (const auto &[name,a] : s.states) {
        d.fields(name,a.id,a.ids,a.states,a.interactive,a.active,a.positions,a.locals,a.plotGivers,
                 a.teams.entries(),a.equipment);
        if (modern) d.fields(a.awakened);
        d.fields(a.perception.perceived,a.perception.seenByParty);
        if (modern) d.fields(a.perception.stealthCountdown,a.perception.pendingHostility,a.bodyBags,a.decayDelays);
        d.fields(a.audio,a.registered);
        if (modern && !a.trapDetections.empty()) d.fields(a.trapDetections);
        if (modern && !a.volumes.empty()) {
            d.fields(unsigned(a.volumes.size()));
            for (const auto &[id,v] : a.volumes)
                d.fields(id,v.object,v.effect,v.holder,v.creator,v.row,v.ability,v.handler,
                         v.at,v.radius,v.width,v.length,v.rectangular,v.initial,v.members);
        }
    }
    d.fields(unsigned(s.zones.size()));
    for (const auto &zone : s.zones) d.fields(zone.index,zone.inside);
    d.fields(unsigned(s.posted.size()));
    // Equal deadlines retain insertion order, including attached effects.
    for (const auto &[when,signal] : s.posted) d.fields(when,signal);

    d.fields(s.map,s.minimapLinks,s.hostility.entries(),s.progression,s.livePlots.values,
             s.commands.sequence(),s.commands.actors,s.combat.actors,s.leaderTurn);
    if (modern) d.fields(s.leaderDirection);
    d.fields(unsigned(s.postures.size()));
    for (const auto &[id,p] : s.postures) d.fields(id,p.hands.main,p.hands.off,p.combatTrees);
    d.fields(unsigned(s.missiles.size()));
    for (const auto &[id,m] : s.missiles) {
        d.fields(id,m.area,m.object,m.arrow);
        if (const auto &r=m.script)
            d.fields(r->target,r->receiver,r->row,r->attachedVisual,r->source);
        if (m.impact) d.fields(*m.impact);
    }
    d.scene(*s.current);

    d.fields(s.gameMode,s.previousMode,s.nextMode,s.modeRequests);
    if (modern) d.fields(s.deathCaptured,s.deathHintRef);
    d.fields(s.storeRequests,s.picker,
             s.pickerStatus,s.hint,s.requests,s.requestedDialog,s.seen,s.talking.has_value());
    if (s.talking) d.fields(s.talking->speaker,s.talking->target,s.talking->cursor);
    d.fields(s.menu,s.panel.active(),s.selectedResponse,unsigned(s.bagPage),unsigned(s.bagSelection));
    if (s.panel.active())
        d.fields(s.panel.showingText(),unsigned(s.panel.selected()),unsigned(s.panel.firstVisible()),
                 s.choices);
    return d.value();
}
} // namespace dao::vita::adventure::checkpoint
