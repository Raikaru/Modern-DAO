#include "snapshot.h"
#include "records.h"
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
class StateDigest : public Records<StateDigest,false> {
    using Records<StateDigest,false>::put;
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
    void put(const c::ActiveEffects &v)
    {
        fields(v.module,v.area,v.nextId,v.byOwner,unsigned(v.pendingCounts().size()));
        for (const auto &[id,start] : v.pendingCounts()) fields(id,unsigned(start));
    }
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
    void put(const creation::Profile &v)
    {
        const auto &id=v.identity;
        fields(id.race,id.gender,id.classId,id.background,id.name,id.preset,id.soundset,
               v.soundSet,v.tacticPreset,v.presetIds,v.quickslots);
    }

    void put(const c::Inventory &v)
    {
        fields(v.module,v.area,v.party,v.holders,v.items,v.templateActors);
        if (modern && !v.approvals.empty()) fields(v.approvals);
    }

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
    void put(const c::Dialog &v)
    {
        // Content identity already pins the bank. Include links and IDs to
        // distinguish which graph is active without loading localized text.
        fields(v.voiceBank,v.end,v.starts,unsigned(v.lines.size()));
        for (const auto &line : v.lines)
            fields(line.text,line.speaker,line.listener,line.condition,line.action,line.children);
    }
    void put(const c::Conversation &v)
    {
        fields(v.graph(),v.begun(),v.ended(),v.ambient(),v.waitsForInput(),v.current(),
               v.choices(),v.used(),v.emptyReply(),v.passed());
    }

public:
    bool extended() const { return modern; }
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
        if (modern && !a.placeableHealth.empty()) {
            d.fields(0x314c4850u,unsigned(a.placeableHealth.size())); // PHL1
            for (const auto &[record,hp] : a.placeableHealth)
                d.fields(record,hp.current,hp.maximum,hp.clearCollision);
        }
        if (modern && !a.atmosphere.empty())
            d.fields(0x314c5441u,a.atmosphere.channels,a.atmosphere.fogColor); // ATL1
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

    // Only present once a quest exists, so older digests are unchanged.
    for (const auto &q : s.livePlots.quests.entries)
        d.fields(q.guid,q.flag,unsigned(q.completed),unsigned(q.orphan));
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
