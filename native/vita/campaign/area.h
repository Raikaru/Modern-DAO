#pragma once

#include "item.h"
#include "location.h"
#include "events.h"
#include "combat.h"
#include "inventory.h"
#include "properties.h"
#include "teams.h"
#include "hostility.h"
#include "progression.h"
#include "effect.h"
#include "maps.h"
#include "plots.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace dao::vita::campaign {
class ScriptBank;
class Worksheets;
struct CreationState;
class Conversation;
struct Dialog;
struct DialogTurn;
// A known gap in the portable command surface. Replay tools may count
// these separately. Malformed input and consistency failures remain fatal.
struct UnsupportedScript : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Each dispatch operates on a snapshot. A consumer may commit its effects
// only when the complete script, including all HANDLEEVENT calls, succeeds.
struct Locals {
    std::map<std::string, int> integers;
    std::map<std::string, std::string> strings, resources;
    std::map<std::string, unsigned> objects;
    std::map<std::string, float> reals;
};
struct ScriptObject : Object {
    ScriptObject() { id = ~0u; }
    int type{};                 // ScriptConst::OBJECT_TYPE_*
    bool active{};
    Locals locals;
};
// As in the PC state table, each of two actions carries a normal and
// alternate destination. A destination of 0xffff leaves the state alone.
struct InteractionAction {
    std::uint16_t id{}, normal{0xffff}, alternate{0xffff};
};
using InteractionState = std::array<InteractionAction, 2>;
struct InstanceName {
    unsigned ref{~0u};
    std::string literal;
};
struct Treasure {
    int rank{}, category{};
};
struct Placeable {
    int baseType{}, state{}, action{};
    bool interactive{}, plot{};
    int pickLock{10};
    bool keyRequired{}, autoRemoveKey{true};
    std::string keyName;
    const std::vector<InteractionState> *states{};
    const InstanceName *popup{};
    std::optional<int> health, maxHealth;
    Treasure treasure;
};
// Script writes narrow to signed SHORT even when the saved overlay is
// wider. A missing value leaves the source ARE/UTP or save field intact.
struct PlaceableHealth {
    std::optional<std::int16_t> current, maximum;
    bool clearCollision{};
    void merge(const PlaceableHealth &later)
    {
        if (later.current) current=later.current;
        if (later.maximum) maximum=later.maximum;
        clearCollision |= later.clearCollision;
    }
    void apply(Placeable &target) const
    {
        if (current) target.health=*current;
        if (maximum) target.maxHealth=*maximum;
    }
};
struct Transition {
    std::string area, waypoint;
    unsigned source;
};
struct LoadHint {
    int id, table;
};
// Only channels touched by the script override the area's authored sky.
struct AtmosphereOverrides {
    std::map<unsigned,float> channels;
    std::optional<ScriptVector> fogColor;
    static bool scalar(unsigned channel)
    {
        return channel<=7 || (channel>=9 && channel<=18) || channel==22 ||
               (channel>=24 && channel<=29);
    }
    bool empty() const { return channels.empty() && !fogColor; }
    void apply(const AtmosphereOverrides &edits,bool reset)
    {
        if (reset) {
            channels.clear();
            fogColor.reset();
        }
        for (const auto &[key,value] : edits.channels) channels[key]=value;
        if (edits.fogColor) fogColor=edits.fogColor;
    }
};
struct AreaAudioChange {
    enum class Kind { sound, musicVolume };
    Kind kind;
    unsigned area;
    std::string tag;
    int value; // enabled flag for sounds, enter state for music volume triggers
};
struct ActionResult {
    int action;
    bool updateState, variation;
};
struct AddInStatus {
    bool enabled{}, requiresAuthorization{}, authorized{}, coreMounted{}, moduleMounted{};
    bool available() const
    {
        return enabled && (!requiresAuthorization || authorized) && coreMounted && moduleMounted;
    }
};
struct NearestQuery {
    unsigned source{~0u}, types{~0u}, count{1};
    std::string tag;
    bool living{}, perceived{}, includeSource{};
    // Run these during selection, before truncating to the requested
    // count. They can see the current script's pending changes.
    std::function<bool(unsigned)> relation, seen;
};
struct AreaEffects;
struct AreaContext {
    ScriptObject owner, area, module;
    std::string handler;        // Compiled script resource without extension
    Placeable placeable;
    // A script dispatched on an area can operate on a door in that area.
    std::function<std::optional<Placeable>(unsigned)> lookupPlaceable;
    std::vector<Object> party;  // Active actors
    std::vector<unsigned> selected;
    unsigned hero{~0u}, controlled{~0u}, leader{~0u};
    int gameMode{};
    int previousGameMode{-1}; // GETGAMEMODE while using the flying camera.
    // Query only, never move the player inside a script. Missing queries
    // cause an error when the command is executed.
    std::function<bool(const Transition &)> canEnter;
    std::function<float(unsigned actor, int id, int mode)> property;
    std::function<bool(unsigned actor, int ability)> modalActive;
    std::function<const std::vector<int> &(int, std::string_view)> rowIds;
    // Pre-recorded random words. Advance the caller's RNG only on commit.
    std::vector<unsigned> random;
    void (*observe)(int command, int argc){};
    // CCModule's live, case-sensitive tag index, including inactive
    // objects. Returning ~0u means the named slot really is absent.
    std::function<unsigned(std::string_view, int)> byTag;
    std::function<std::optional<ScriptLocation>(unsigned)> location;
    // The follower slot is relative to the controlled party member.
    // The host tests occupancy against its current movement world.
    std::function<ScriptVector(unsigned follower,unsigned slot,const ScriptLocation &leader)>
        formationPosition;
    // Flagged SETPOSITION resolves through the actor's movement grid
    // within five metres. A failed safe search leaves the actor in place.
    std::function<std::optional<ScriptVector>(unsigned actor, ScriptVector desired, bool formation)>
        safePosition;
    std::optional<ScriptLocation> currentLocation(unsigned id, const AreaEffects &) const;
    std::function<std::vector<unsigned>(const NearestQuery &)> nearest;
    std::function<const ScriptObject *(unsigned)> lookupObject;
    // Externally supplied settings only. No script receives a file path.
    std::function<std::string(std::string_view, std::string_view)> readSetting;
    bool startupCutsceneRequested{};
    std::function<bool(std::string_view)> hasCutscene;
    bool skipCutscenes{};
    std::function<std::string(std::string_view)> cutsceneEndScript;
    const Plots *plots{};
    unsigned plotSnapshot{~0u}; // New campaign unless a saved overlay is selected
    const ScriptBank *bank{};
    // A replay can supply a recorded tick count. Normal gameplay reads
    // the portable monotonic clock.
    std::optional<unsigned> milliseconds;
    // EC::ITimer::GetTotalSeconds tracks elapsed real/simulated time.
    // Its value is independent of the calendar loaded from a save.
    std::optional<int> worldSeconds;
    const Worksheets *worksheets{};
    const Hostility *hostility{};
    std::function<GroupMember(unsigned)> groupMember;
    const std::vector<PoolMember> *pool{};
    std::optional<int> autoLevelDefault;
    std::function<unsigned(unsigned actor)> charType;
    std::function<int(unsigned actor)> package;
    bool autoSaveEnabled{true};
    const PlotState *livePlots{};
    std::function<std::string(unsigned)> localized;
    std::function<std::string(unsigned)> objectName;
    std::function<bool(unsigned actor, int ability)> hasAbility;
    unsigned floatSeed{}; // RANDOMFLOAT has its own stream beginning with zero.
    std::function<int(unsigned actor)> money;
    std::function<bool(unsigned actor)> hasBodyBag;
    std::function<bool(unsigned)> interactive;
    std::function<const Actor *(unsigned)> savedActor;
    // Only the host's active add-in manager supplies these records.
    // A base campaign with no mounted add-ins has no enabled entries.
    std::function<AddInStatus(std::string_view)> addIn;
    bool autoScreenshots{};
    std::function<unsigned(unsigned)> appearance;
    std::function<unsigned(unsigned)> modelLod;
    std::function<bool(unsigned actor,unsigned trigger)> inTrigger;
    std::function<std::vector<int>(unsigned)> areaAbilities;
    std::function<unsigned(unsigned)> areaEffectCreator;
    const PropertyState *statistics{};
    std::function<std::optional<bool>(unsigned)> immortal;
    const Teams *teams{};
    unsigned nextEffectId{1};
    std::function<std::string(unsigned)> defaultDialog;
    std::function<std::shared_ptr<const Dialog>(const std::string &)> dialog;
    const ActiveEffects *effects{};
    // Execute APPLY_EFFECT on the target inside the originating script.
    // Disabled hosts receive unhandled requests for inspection only.
    bool scriptEffects{};
    // For GetEffectsByCreator, enumerate the creator's area object IDs
    // in live area order, followed by the area ID. Empty for no area.
    std::function<std::vector<unsigned>(unsigned creator)> effectOwners;
    const Progression *progression{};
    const Inventory *inventory{};
    const CreationState *creation{};
    // Host factories use a transactional ID allocator and extensionless
    // resource names from the converted character assets.
    std::function<Inventory(const std::string &)> creationTemplate;
    std::function<InventoryItem(const std::string &)> creationItem;
    const std::map<std::string,InventoryItem> *itemTemplates{};
    // Shared by all object types. Preview the nth free ID without
    // advancing the allocator until the full event is committed.
    std::function<unsigned(unsigned ordinal)> allocateItem;
    // Newly visited areas have their own persistent loadouts. A saved
    // owner takes precedence over all placement metadata for that ID.
    const Inventory *templateInventory{};
    std::function<const ItemHolder *(unsigned)> actorMetadata;
    const Inventory *inventoryOf(unsigned id) const;
    const ItemHolder *holder(unsigned id) const;
    const Actor *actorData(unsigned id) const;
    const CombatState *combat{};
    // Supply the full current/previous queue when movement and ability
    // commands coexist with attacks. The combat-only replay uses its
    // attack records directly.
    std::function<std::optional<ActorCommand>(unsigned actor, bool previous)> actorCommand;
    std::function<bool(unsigned actor)> isConjuring;
    // GetCommandQueueSize reads commandQueue, excluding the current action.
    std::function<unsigned(unsigned actor)> pendingCommandCount;
    // Zero-based index into the waiting queue after this handler's edits.
    std::function<std::optional<ActorCommand>(unsigned actor,unsigned index,const AreaEffects &)> pendingCommand;
    // Preview staged command edits in script order, without mutating live queues.
    std::function<unsigned(unsigned actor,const AreaEffects &)> previewPendingCount;
    // CCObject::HasCommandOfType(0x20) including pending script edits.
    std::function<bool(unsigned actor,const AreaEffects &)> hasExecuteEffect;
    std::function<std::optional<EffectClip>(unsigned actor,int row,unsigned partner)> effectClip;
    // Hosts with movement and animation state can resolve weapon posture
    // changes directly into ordered command and overlay requests.
    std::function<CombatPose(unsigned actor,const AreaEffects &)> combatPose;
    unsigned combatRandom{1}; // PC CRT rand stream, independent of script Random.
    unsigned nextCommandSequence{1};
    int difficultyLevel{1}; // CClientOptions::RegisterOption default
    bool showGore{true};
    bool autoPauseCombat{}, paused{};
    const std::vector<std::string> *packages{}; // mounted CampaignCIFPackagesList, lower case
    const PerceptionState *perception{};
    // CRoom::SeesRoom. The campaign host supplies the two actual rooms.
    std::function<bool(unsigned observer, unsigned target)> roomsVisible;
    std::function<bool(ScriptVector from,ScriptVector to)> lineOfSight;
};
struct LocalWrite {
    unsigned object;
    std::string name;
    int value;
};
struct StringWrite {
    unsigned object;
    std::string name, value;
};
struct RealWrite {
    unsigned object;
    std::string name;
    float value;
};
struct ObjectWrite {
    unsigned object;
    std::string name;
    unsigned value;
};
struct CreatureSound {
    unsigned actor;
    int soundSet;
    float volume;
};
struct PositionalSound {
    unsigned actor;
    std::string name;
    ScriptVector position;
};
struct OverlayAnimation {
    unsigned actor;
    int animation;
    bool flag;
    float blend;
};
struct ActivationAnimation {
    unsigned object;
    bool enabling;
    int animation, visual;
    // CCObject::BlendLength(length,-2) takes 20 percent. The clip length
    // comes from the loaded model, never from the script's animation ID.
    int waitMs(int lengthMs) const { return lengthMs - lengthMs / 5; }
};
struct CutsceneRequest {
    std::string resource;
    unsigned object;
    int firstOption, lastOption;
    std::vector<Object> bindings;
};
struct CharacterCreation {
    unsigned actor;
    int mode; // 0 new character, 1 level up
    bool enableImport;
};
struct PopupRequest {
    int message{}, row{}, inputText{};
    unsigned object{~0u};
    std::array<int, 4> buttons{};
    bool showInputBox{}, hasCallbacks{};
};
struct StageSelection {
    std::string area, picker;
};
struct Journey {
    std::string encounter, waypoint;
    unsigned startPin{~0u};
    bool hasEncounter() const { return !encounter.empty() && !waypoint.empty(); }
};
struct MinimapLink {
    std::string first, second;
};
struct ActorSwitch {
    std::string tag;
    bool active;
};
// A script can recruit, dismiss and query the same creature in one turn.
// Keep the active party and the larger follower pool distinct throughout.
struct PartyUpdate {
    std::vector<PoolMember> pool;
    std::vector<Object> active;
    std::vector<unsigned> selected;
    unsigned controlled{~0u}, leader{~0u};
    std::map<unsigned,Actor> recruits;
};
struct ActorUpdate {
    std::optional<std::string> eventScript;
    std::optional<float> heartbeat; // seconds, zero stops and resets the timer
    std::optional<bool> plot, immortal;
    std::optional<int> rank, aiLevel; // AI level -1 releases the lock
    std::optional<SavedTactics> tactics;
    std::optional<std::vector<int>> abilities;
    std::optional<Quickslots> quickslots;
    std::optional<int> decayDelayMs;
    std::optional<unsigned> bodyBagId;
    std::optional<bool> statue;
    std::optional<bool> controllable;
    std::optional<RoamState> roam;
    std::optional<bool> lookAtEnabled;
    std::optional<bool> weaponTrail;
    std::optional<std::vector<int>> activeModals;
};
struct MoneyChange {
    unsigned actor;
    int amount;
    bool shared, assign, notify;
    int apply(int prior) const { return assign ? amount : int(unsigned(prior) + unsigned(amount)); }
};
struct StoryCapture {
    bool hideInterface{};
    unsigned title{}, description{}, category{};
    std::string event;
};
struct FloatingText {
    unsigned object;
    std::string text;
    int style, color;
    float duration;
    enum class Kind { world, status, portrait, areaUnlocked } kind{Kind::world};
    std::string icon{};
};
struct DialogRequest {
    unsigned speaker, target;
    std::shared_ptr<const Dialog> graph;
};
struct HomingProjectile {
    unsigned target{~0u}, receiver{~0u};
    int row{}, attachedVisual{};
    ScriptVector source{};
};

struct AreaEffects {
    unsigned instructions{}, commands{}, scripts{}, randomConsumed{};
    std::vector<LocalWrite> locals;
    std::vector<Signal> queued;
    std::map<unsigned,HomingProjectile> projectiles;
    std::map<unsigned,AreaEvent> projectileEvents;
    std::optional<Transition> transition;
    std::optional<LoadHint> hint;
    std::optional<ActionResult> action;
    std::optional<int> state;
    // All state transitions in script order, including the dispatch owner.
    // state above remains the owner's final value for standalone consumers.
    std::vector<std::pair<unsigned,int>> placeableStates;
    std::map<unsigned,int> trapDetections;
    std::map<unsigned,PlaceableHealth> placeableHealth;
    std::optional<bool> interactive;
    std::vector<StringWrite> strings;
    std::vector<RealWrite> reals;
    std::vector<ObjectWrite> objectLocals;
    std::vector<MapChange> map;
    std::optional<Journey> journey;
    std::optional<CutsceneRequest> cutscene;
    std::vector<std::string> skippedCutscenes;
    std::optional<CharacterCreation> characterCreation;
    std::shared_ptr<CreationState> creation;
    std::optional<int> partyPickerStatus;
    std::optional<PartyUpdate> partyUpdate;
    std::map<unsigned,ActorUpdate> actorUpdates;
    bool requestAutoSave{};
    bool showPartyPicker{};
    bool preloadCharacterCreation{};
    unsigned plotReads{}, plotScripts{};
    unsigned worksheetReads{};
    std::vector<PopupRequest> popups;
    std::vector<GroupChange> groupChanges;
    std::vector<MinimapLink> minimapLinks;
    std::optional<unsigned> revealArea;
    std::map<unsigned,AchievementProgress> achievements;
    std::vector<StoryEvent> story;
    ApprovalChanges approvalChanges;
    std::vector<std::pair<unsigned,int>> approvalNotices;
    std::optional<StageSelection> stage;
    std::vector<PlotChange> plotChanges;
    std::vector<ActorSwitch> actorSwitches;
    std::vector<unsigned> seenLines;
    std::optional<unsigned> floatSeed;
    std::vector<MoneyChange> moneyChanges;
    std::vector<std::pair<unsigned, bool>> interactionChanges;
    std::vector<std::pair<unsigned, bool>> plotGivers;
    std::vector<StoryCapture> captures;
    std::vector<FloatingText> floating;
    std::vector<PropertyChange> propertyChanges;
    std::vector<TeamMember> teamChanges;
    std::optional<unsigned> nextEffectId;
    std::vector<EffectApplication> applications;
    std::optional<bool> currentEffectValid;
    std::vector<unsigned> clearAmbient;
    std::optional<DialogRequest> beginDialog;
    std::vector<std::pair<unsigned,bool>> activeChanges;
    std::vector<LevelChange> levelChanges;
    std::vector<MembershipChange> memberships;
    std::optional<TrainingState> training;
    std::vector<TrainingUpdate> trainingUpdates;
    std::optional<float> cameraZoomTarget; // CameraControllerExplore's [-1, 1] target
    std::vector<std::pair<unsigned,bool>> clearCommands; // (object, hard)
    // Indices in clearCommands that also interrupt a running static
    // command. Waiting static commands always survive the clear.
    std::vector<unsigned> clearIncludingStatic;
    // In allocation order, including temporary grants merged into an
    // existing stack. A rejected event consumes no object IDs.
    static constexpr unsigned maxIssuedIds=1024;
    std::vector<unsigned> issuedIds;
    std::vector<std::pair<unsigned,bool>> indestructible; // item ID and new value
    InventoryChanges inventoryChanges;
    std::vector<std::pair<unsigned,int>> capacities; // inventory owner and backpack limit
    InventoryChanges templateInventoryChanges;
    std::vector<std::pair<unsigned,bool>> templateIndestructible;
    std::vector<std::pair<unsigned,int>> templateCapacities;
    std::vector<AreaAudioChange> audio;
    AtmosphereOverrides atmosphere;
    bool resetAtmosphere{};
    std::vector<CreatureSound> soundSets;
    std::vector<PositionalSound> positionalSounds;
    std::optional<int> timeBeforeDecay; // milliseconds, applied to future corpse decay
    // Create or reposition a gen_ip_bodybag proxy. Loot remains on the
    // creature until the scene processes a transfer or corpse decay.
    std::map<unsigned,ScriptLocation> bodyBags;
    // The animation host skips overlays if the current state is 1.
    std::vector<OverlayAnimation> overlays;
    std::vector<CombatTransition> combatTransitions;
    // Active creatures receive movement-controller desired facing. Other
    // scene objects apply their orientation immediately.
    std::vector<std::pair<unsigned,ScriptVector>> facings;
    std::vector<std::pair<unsigned,ScriptVector>> positions;
    // The display layer checks attacker hostility and screen bounds.
    // SignalDamage only requests an indicator, never a health change.
    std::vector<std::pair<unsigned,unsigned>> damageIndicators;
    std::vector<ActivationAnimation> activationAnimations;
    std::vector<EffectRemoval> removals;
    std::vector<PerceptionChange> perception;
    CombatChanges combat;
    std::vector<CommandRequest> orders;
    // Preserve interleaved script writes. True indexes orders, false
    // indexes clearCommands. Neither list is reordered by priority here.
    std::vector<std::pair<bool,unsigned>> commandEdits;
    std::optional<unsigned> nextCommandSequence;
    std::optional<unsigned> nextCombatRandom;
    std::optional<bool> pause;
    // Base mode requests replace earlier base requests. Nonbase modes
    // enter a FIFO. Current mode changes on the controller's next tick.
    std::optional<int> requestedGameMode;
    std::vector<int> queuedGameModes;
    std::optional<bool> capturedOnDeath;
    std::optional<unsigned> deathHint;
    std::vector<unsigned> openStores;
    void applyLocals(unsigned object, Locals &target) const;
};

// CCCreatureStats::ForScript_CanUseConditionedAbility. This only checks the
// requested conditions. Knowledge, resource cost and cooldown are separate.
bool canUseConditionedAbility(const AreaContext &,unsigned actor,int ability,
                              int mask = 0x7fffffff,const AreaEffects *staged = nullptr,
                              int *reason = nullptr);

// Only trusted unmodified compiled scripts from the local game installation.
// The original VM runs each handler. Unsupported calls throw and produce
// no effects. The caller retains ownership of the area and activation state.
class Scripts {
    std::map<std::string, std::vector<std::uint8_t>> programs_;
public:
    void add(std::string name, std::vector<std::uint8_t> ncs);
    const auto &resources() const { return programs_; }
    const std::vector<std::uint8_t> &find(std::string name) const;
    // Resource constants only. Runtime-computed references are not inferred.
    std::vector<std::string> references(std::string name) const;
    AreaEffects dispatch(const AreaContext &context, const AreaEvent &event) const;
    // Apply due creature regeneration pulses in actor update order.
    AreaEffects regenerate(const AreaContext &,const std::vector<unsigned> &actors) const;
    // RunScript(name, OBJECT_INVALID, false, -1), used by cutscene completion.
    AreaEffects standalone(const AreaContext &context, std::string name) const;
    // Run one complete dialogue turn, sharing uncommitted script state
    // across all gates and actions. A failed turn leaves the cursor intact.
    AreaEffects converse(const AreaContext &, Conversation &, const DialogTurn &) const;
    AreaEffects expire(const AreaContext &,const std::vector<EffectRemoval> &due) const;
    AreaEffects deathblow(const AreaContext &,unsigned target,int row,bool placement) const;
    // UseAbilityStart attaches a held visual to the caster. Its ID is
    // passed to ActiveEffects::startHeldVisual on the first Conjure tick.
    AreaEffects conjuration(const AreaContext &,int ability,int visual,int durationMs) const;
    AreaEffects interruptConjuration(const AreaContext &,int ability) const;
    AreaEffects releaseEffectPair(const AreaContext &,unsigned partner,unsigned creator,int ability) const;
};
} // namespace dao::vita::campaign
