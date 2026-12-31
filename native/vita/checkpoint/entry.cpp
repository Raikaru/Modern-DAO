#include "entry.h"

#include "records.h"
#include "wire.h"
#include <cmath>
#include <utility>

namespace dao::vita::adventure::checkpoint {

// The area image is an optional local acceleration for a verified save.
// Fixed widths avoid leaking pointers or depending on the host's ABI.
// Decode into an isolated session, with separate byte and allocation bounds.
class EntryCodec : public Records<EntryCodec,true> {
    using Records<EntryCodec,true>::put;
    static constexpr unsigned maxCount=65536;
    static constexpr unsigned maxMemory=16u<<20;
    const std::vector<std::uint8_t> &bytes;
    std::vector<std::uint8_t> *output{};
    unsigned pos{},memory{};
    bool reading() const { return !output; }

    void reserve(unsigned count,std::size_t each)
    {
        wire::require(count<=maxCount && count<=(maxMemory-memory)/each);
        memory+=unsigned(count*each);
    }
    void word(unsigned &v)
    {
        if (reading()) {
            wire::require(pos<=bytes.size() && bytes.size()-pos>=4);
            v=0;
            for (unsigned shift=0;shift<32;shift+=8) v|=unsigned(bytes[pos++])<<shift;
        } else {
            wire::require(output->size()<=wire::maxPayload-4);
            for (unsigned shift=0;shift<32;shift+=8) output->push_back(std::uint8_t(v>>shift));
        }
    }
    template<class T, std::enable_if_t<std::is_integral_v<T> || std::is_enum_v<T>,int> = 0>
    void put(T &v)
    {
        static_assert(sizeof(T)<=8);
        unsigned low=reading()?0:unsigned(v);
        word(low);
        if constexpr (sizeof(T)>4) {
            unsigned high=reading()?0:unsigned(std::uint64_t(v)>>32);
            word(high);
            if (reading()) v=T((std::uint64_t(high)<<32)|low);
        } else if (reading()) {
            if constexpr (std::is_same_v<T,bool>) wire::require(low<=1);
            v=static_cast<T>(low);
            wire::require(unsigned(v)==low);
        }
    }
    void put(float &v)
    {
        auto raw=reading()?0u:wire::bits(v);
        word(raw);
        if (reading()) std::memcpy(&v,&raw,sizeof(v));
    }
    void put(std::string &value)
    {
        unsigned size=reading()?0:unsigned(value.size());
        word(size);
        reserve(size,1);
        if (reading()) {
            wire::require(size<=bytes.size()-pos);
            value.assign(reinterpret_cast<const char *>(bytes.data()+pos),size);
            pos+=size;
        } else {
            wire::require(size<=wire::maxPayload-output->size());
            output->insert(output->end(),value.begin(),value.end());
        }
    }
    template<class T> void put(std::optional<T> &v)
    {
        bool present=bool(v);
        put(present);
        if (reading()) {
            if (!present) v.reset();
            else if constexpr (std::is_same_v<T,RunningOrder>) v.emplace(c::ActorCommand{},0);
            else v.emplace();
        }
        if (present) put(*v);
    }
    template<class T> void put(std::shared_ptr<const T> &v)
    {
        bool present=bool(v);
        put(present);
        if (!present) { if (reading()) v.reset(); return; }
        reserve(1,sizeof(T));
        if (reading()) {
            auto value=std::make_shared<T>();
            put(*value);
            v=std::move(value);
        } else {
            auto value=*v;
            put(value);
        }
    }
    template<class A,class B> void put(std::pair<A,B> &v) { fields(v.first,v.second); }
    template<class T,std::size_t N> void put(std::array<T,N> &v)
    {
        for (auto &element : v) put(element);
    }
    template<class C> unsigned count(const C &v,std::size_t overhead=0)
    {
        unsigned n=reading()?0:unsigned(v.size());
        word(n);
        reserve(n,overhead+sizeof(typename C::value_type));
        return n;
    }
    template<class C> void sequence(C &v)
    {
        const auto n=count(v);
        if (reading()) { v.clear(); v.resize(n); }
        for (auto &value : v) put(value);
    }
    template<class T> void put(std::vector<T> &v) { sequence(v); }
    template<class T> void put(std::deque<T> &v) { sequence(v); }
    template<class T> void put(std::set<T> &v)
    {
        const auto n=count(v,48);
        if (reading()) {
            v.clear();
            for (unsigned i=0;i<n;++i) {
                T key{};
                put(key);
                wire::require(v.insert(std::move(key)).second);
            }
        } else {
            for (auto key : v) put(key);
        }
    }
    template<class C> void mapping(C &v)
    {
        const auto n=count(v,48);
        if (reading()) {
            v.clear();
            for (unsigned i=0;i<n;++i) {
                typename C::key_type key{};
                typename C::mapped_type value{};
                fields(key,value);
                v.emplace(std::move(key),std::move(value));
            }
            wire::require(v.size()==n);
        } else {
            for (auto &[key,value] : v) {
                auto copy=key;
                fields(copy,value);
            }
        }
    }
    template<class K,class V,class Less> void put(std::map<K,V,Less> &v) { mapping(v); }
    template<class K,class V> void put(std::multimap<K,V> &v) { mapping(v); }

    void put(c::SavedStat &v)
    {
        fields(v.list,v.id,v.base,v.modifier,v.current,v.regen,v.combatRegen);
    }
    void put(c::Actor &v)
    {
        fields(v.id,v.tag,v.race,v.followerState,v.active,v.abilities,v.properties,v.activeModals,
               v.saved,v.position,v.gender,v.stealth,v.team,v.autoLevel,v.immortal,v.canLevelUp,
               v.appearance,v.resource,v.conversation);
    }
    void put(c::Snapshot &v)
    {
        fields(v.party,v.pool,v.leader,v.controlled,v.reserve,v.money,v.area,v.moduleId,
               v.areaId,v.partyId,v.autoLevelDefault,v.hostility,v.seenLines);
    }
    void put(c::Inventory &v)
    {
        fields(v.module,v.area,v.party,v.holders,v.items,v.templateActors,v.approvals);
    }
    void put(c::ActiveEffects &v)
    {
        fields(v.module,v.area,v.nextId,v.byOwner);
        std::map<unsigned,unsigned> pending;
        if (!reading()) for (auto [owner,start] : v.pendingCounts()) pending.emplace(owner,unsigned(start));
        put(pending);
        if (reading()) v.restorePending(pending);
    }
    void put(c::Hostility &v)
    {
        auto entries=v.entries();
        put(entries);
        if (reading()) {
            v={};
            for (const auto &[a,b] : entries) wire::require(a>b && v.set(a,b,1));
        }
    }
    void put(c::Teams &v)
    {
        auto members=v.entries();
        put(members);
        if (reading()) {
            v={};
            for (const auto &m : members) v.add(m.object,m.type,m.team);
        }
    }
    void put(c::AchievementProgress &v) { fields(v.count,v.unlocked); }
    void put(c::StoryEvent &v) { fields(v.id,v.playSeconds); }
    void put(c::Progression &v)
    {
        auto &t=v.training;
        fields(v.levels,v.memberships,v.quickslots,v.approvalChanges,v.story,
               v.exploredAreas,v.lookAtEnabled,v.achievements,
               t.showTutorials,t.completed,t.mode,t.step,t.waitEvent,t.waitArgument);
    }
    void put(c::DialogSwitch &v) { fields(v.actor,v.when); }
    void put(c::DialogLine &v)
    {
        fields(v.text,v.icon,v.animation,v.language,v.visibility,v.reply,v.ambient,
               v.skip,v.cut,v.fast,v.noVoice,v.stageHere,v.revert,v.speaker,v.listener,
               v.stage,v.slide,v.condition,v.action,v.children,v.switches);
    }
    void put(c::Dialog &v) { fields(v.voiceBank,v.end,v.starts,v.lines); }
    void put(c::HomingProjectile &v) { fields(v.target,v.receiver,v.row,v.attachedVisual,v.source); }
    void put(c::AbilityVolume &v)
    {
        fields(v.object,v.effect,v.holder,v.creator,v.row,v.ability,v.handler,
               v.at,v.radius,v.width,v.length,v.rectangular,v.initial,v.members);
    }
    void put(c::PlaceableHealth &hp)
    {
        fields(hp.current,hp.maximum,hp.clearCollision);
        wire::require((hp.current || hp.maximum) && (!hp.clearCollision || hp.current));
    }
    void put(c::AtmosphereOverrides &sky)
    {
        fields(sky.channels,sky.fogColor);
        for (const auto &[mode,value] : sky.channels)
            wire::require(c::AtmosphereOverrides::scalar(mode) && std::isfinite(value));
        if (sky.fogColor) {
            const auto &v=*sky.fogColor;
            wire::require(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z));
        }
    }
    // Each section is optional. Unchanged DAE1 images keep their original
    // bytes. Older readers fall back to the journal on unknown trailers.
    template<class T>
    void areaExtension(Session &s,unsigned marker,T Session::State::*member)
    {
        unsigned areas=0;
        if (reading()) {
            if (pos==bytes.size()) return;
            unsigned tag{};
            word(tag);
            if (tag!=marker) { pos-=4; return; } // The next section may be present.
            word(areas);
            wire::require(areas && areas<=s.states.size());
            for (unsigned i=0;i<areas;++i) {
                std::string name;
                put(name);
                const auto it=s.states.find(name);
                wire::require(it!=s.states.end());
                auto &changes=it->second.*member;
                wire::require(changes.empty());
                put(changes);
                wire::require(!changes.empty());
                if constexpr (std::is_same_v<T,decltype(Session::State::placeableHealth)>) {
                    wire::require(changes.size()<=it->second.ids.size());
                    for (const auto &change : changes) wire::require(it->second.ids.count(change.first));
                }
            }
        } else {
            for (const auto &entry : s.states)
                if (!(entry.second.*member).empty()) ++areas;
            if (!areas) return;
            fields(marker,areas);
            for (auto &[key,area] : s.states) if (!(area.*member).empty()) {
                auto name=key;
                fields(name,area.*member);
            }
        }
    }
    void put(c::QuestEntry &v) { fields(v.guid,v.flag,v.completed,v.orphan); }
    void questExtension(Session &s)
    {
        constexpr unsigned marker=0x31474c51; // QLG1
        auto &entries=s.livePlots.quests.entries;
        unsigned tag=marker;
        if (reading()) {
            // Starting the campaign may already have opened quests. The
            // image replaces them, and no section means there were none.
            entries.clear();
            if (pos==bytes.size()) return;
            word(tag);
            if (tag!=marker) { pos-=4; return; }
        } else {
            if (entries.empty()) return;
            word(tag);
        }
        put(entries);
        std::set<std::string> seen;
        for (const auto &entry : entries) {
            const auto *plot=s.files.plots.find(entry.guid);
            wire::require(plot && plot->entryType==1 && plot->flags.count(entry.flag) &&
                          seen.insert(entry.guid).second);
        }
    }
    void put(Session::State &v)
    {
        fields(v.id,v.ids,v.states,v.interactive,v.active,v.positions,v.locals,v.plotGivers,
               v.teams,v.equipment,v.awakened,v.perception.perceived,v.perception.seenByParty,
               v.perception.stealthCountdown,v.perception.pendingHostility,v.bodyBags,v.decayDelays,
               v.audio,v.registered,v.trapDetections,v.volumes);
    }
    void put(Session::Heartbeat &v) { fields(v.period,v.elapsed); }
    void put(Session::Posture &v) { fields(v.hands.main,v.hands.off,v.combatTrees); }
    void put(Session::Missile &v) { fields(v.area,v.object,v.arrow,v.script,v.impact); }
    void put(Progress &v)
    {
        fields(v.loaded,v.refused,v.orders,v.arrivals,v.instructions,v.randomWords,
               v.triggerEntries,v.triggerExits,v.triggerErrors,v.moduleEvents,v.objectEvents,
               v.pendingReceivers,v.eventErrors,v.conversations,v.lines,v.replies,v.plotChanges,
               v.silentCuts,v.actorEvents,v.ordersStarted,v.ordersFinished,v.ordersDeferred,
               v.attackOrders,v.windups,v.impacts,v.reactions,v.soundRequests,v.effectRemovals,
               v.motionFallbacks,v.effectApplications,v.damageIndicators,v.loadedArrows,v.shots,
               v.blockedShots,v.misses,v.npcMoves,v.npcBlocked,v.npcAttacks,v.npcImpacts,
               v.modeChanges,v.storeRequests,v.healthDrops,v.combatTransitions,v.hostileDeaths,
               v.partyDeaths,v.weaponChanges,v.casts,v.castImpacts,v.healthLost,v.openingEvents,
               v.openingInstructions,v.skippedCutscenes,v.creationRequests,v.createdHeroes,
               v.areaEnter,v.areaSpecial,v.areaPreExit,v.areaPostExit,v.areaExit,v.joined,
               v.departed,v.heartbeats,v.autosaveRequests,v.perceptionChecks,v.appearances,
               v.disappearances,v.spawns,v.placeableChanges);
    }

    void session(Session &s,std::string &area,std::string &waypoint)
    {
        unsigned signature=0x31454144; // DAE1
        fields(signature,area,waypoint);
        wire::require(signature==0x31454144 && world::resourceName(area) && !waypoint.empty());
        fields(s.ticks,s.random.state,s.visual.state,s.floatSeed,s.awaySeed,s.playerId,
               s.nextId,s.nextEffectId,s.reserved,s.files.party,s.files.createdInventory,
               s.files.effects,s.selection,s.packages,s.changedScripts,s.spawned,s.weaponTrails,
               s.aiLevels,s.decayMs,s.regenerationMs,s.heartbeats);
        wire::require(s.statistics && s.files.createdInventory && s.files.effects &&
                      !s.files.party.party.empty() && s.files.party.area==area);

        auto values=s.statistics->overrides();
        auto templates=s.statistics->templateIds();
        fields(values,templates);
        if (reading()) s.statistics->restore(std::move(values),std::move(templates));

        fields(s.module,s.persistent,s.partyInteraction,s.states,s.posted,s.map,
               s.minimapLinks,s.hostility,s.progression,s.livePlots.values);
        auto sequence=s.commands.sequence();
        fields(sequence,s.commands.actors,s.combat.actors,s.leaderTurn,s.leaderDirection,
               s.postures,s.missiles,s.gameMode,s.previousMode,s.nextMode,s.modeRequests,
               s.deathCaptured,s.deathHintRef,s.storeRequests,s.picker,s.pickerStatus,
               s.hint,s.requests,s.requestedDialog,s.seen,s.selectedResponse,s.totals);
        unsigned page=unsigned(s.bagPage),selection=unsigned(s.bagSelection);
        fields(page,selection);
        areaExtension(s,0x314c4850,&Session::State::placeableHealth); // PHL1
        areaExtension(s,0x314c5441,&Session::State::atmosphere);     // ATL1
        questExtension(s);
        if (reading()) {
            Orders::Update update;
            update.sequence=sequence;
            s.commands.commit(std::move(update));
            s.bagPage=page;
            s.bagSelection=selection;
        }
        wire::require(s.totals.loaded && s.states.count(area) &&
                      s.states.at(area).id==s.files.party.areaId &&
                      s.files.createdInventory->area==s.files.party.areaId &&
                      s.posted.size()<=4096);
    }
public:
    explicit EntryCodec(const Arrival &entry) : bytes(entry.data) {}
    explicit EntryCodec(Arrival &entry) : bytes(entry.data), output(&entry.data) {}
    template<class... T> void fields(T &...values) { (put(values), ...); }
    bool extended() const { return true; }

    void save(Session &s,std::string waypoint)
    {
        wire::require(!reading() && s.current && !s.files.saved && !s.talking &&
                      !s.paused() && !s.panel.active() && s.profile);
        auto area=s.name();
        session(s,area,waypoint);
    }
    void load(Session &s,const std::string &expected,unsigned ticks)
    {
        wire::require(reading() && !s.current && !s.pending && s.profile && !s.files.saved);
        std::string area,waypoint;
        session(s,area,waypoint);
        wire::require(area==expected && pos==bytes.size() && ticks==s.ticks);
        s.stage(area,waypoint,{},world::unknown);
        wire::require(s.finishTransition(nullptr));
    }
};

void captureEntry(Session &s,const std::string &waypoint,Arrival &out) noexcept
{
    out={};
    try {
        EntryCodec(out).save(s,waypoint);
    } catch (const std::exception &) {
        // An optional image can never invalidate travel or prevent saving.
        out={};
    }
}

void restoreEntry(Session &s,const Arrival &entry,const std::string &area)
{
    EntryCodec(entry).load(s,area,entry.ticks);
}
} // namespace dao::vita::adventure::checkpoint
