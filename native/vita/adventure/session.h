#pragma once

#include "area/scene.h"
#include "area/stream.h"
#include "area/ui/panel.h"
#include "campaign/catalog.h"
#include "campaign/dialog.h"
#include "campaign/interaction.h"
#include "campaign/bank.h"
#include "campaign/module.h"
#include "campaign/plots.h"
#include "campaign/progression.h"
#include "campaign/saved_objects.h"
#include "campaign/talk.h"
#include "campaign/worksheets.h"
#include "campaign/weapon_action.h"
#include "campaign/volume.h"
#include "checkpoint/snapshot.h"
#include "random.h"
#include "orders.h"
#include "templates.h"
#include "creator.h"

#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace dao::vita::adventure {
namespace checkpoint { class EntryCodec; struct Arrival; }
struct Start {
    std::string resource, waypoint;
    unsigned snapshot = 0;
    GameRandom stream{};
    // Only --area-actors packs preserve original placement coordinates.
    bool placedActors = false;
};
struct Files {
    std::string directory;
    std::string release; // Immutable QA content identity, empty for standalone packs.
    // Only the QA edition reads a catalog. The standalone build uses
    // the converter's ordinary areas, scenes and root directories.
    std::map<std::string,std::string> catalog;
    std::uint32_t budget = 0;
    unsigned maxActors=Population::capacity;
    Start start;
    campaign::Interactions rules;
    campaign::Snapshot party;
    std::optional<campaign::SavedObjects> saved;
    // The original creation and creature templates are independent of
    // saved object IDs. A fresh campaign starts with no saved snapshot.
    std::optional<Templates> templates;
    std::optional<campaign::Inventory> createdInventory;
    std::optional<campaign::ActiveEffects> effects;
    campaign::Module definition;
    campaign::Plots plots;
    std::unique_ptr<campaign::ScriptBank> programs;
    std::unique_ptr<campaign::DialogBank> dialogs;
    std::unique_ptr<campaign::Worksheets> tables;
    campaign::TalkTables text;

    // The start file is an explicit opt-in. All files are private, produced
    // off-device. Normal asset and benchmark modes never require them.
    static Files read(const std::string &directory, std::uint32_t budget);
    static Files readCache(const std::string &directory, const std::string &release, std::uint32_t budget);
    std::string areas() const;
    std::string scenes(const std::string &resource) const;
    world::Bytes areaActors(const std::string &resource) const;
    bool hasScene(const std::string &resource) const;
private:
    std::string path(const std::string &name) const;
    void load();
};

struct Progress {
    unsigned loaded = 0, refused = 0, orders = 0, arrivals = 0;
    unsigned instructions = 0, randomWords = 0;
    unsigned triggerEntries = 0, triggerExits = 0, triggerErrors = 0;
    unsigned moduleEvents = 0, objectEvents = 0, pendingReceivers = 0, eventErrors = 0;
    unsigned conversations = 0, lines = 0, replies = 0, plotChanges = 0;
    unsigned silentCuts = 0;
    unsigned actorEvents = 0, ordersStarted = 0, ordersFinished = 0, ordersDeferred = 0;
    unsigned attackOrders = 0, windups = 0, impacts = 0, reactions = 0;
    unsigned soundRequests = 0, effectRemovals = 0, motionFallbacks = 0;
    unsigned effectApplications = 0, damageIndicators = 0;
    unsigned loadedArrows = 0, shots = 0, blockedShots = 0, misses = 0;
    unsigned npcMoves = 0, npcBlocked = 0, npcAttacks = 0, npcImpacts = 0;
    unsigned modeChanges = 0, storeRequests = 0;
    unsigned healthDrops = 0, combatTransitions = 0;
    unsigned hostileDeaths = 0, partyDeaths = 0, weaponChanges = 0;
    unsigned casts = 0, castImpacts = 0;
    float healthLost = 0;
    unsigned openingEvents=0, openingInstructions=0, skippedCutscenes=0;
    unsigned creationRequests=0, createdHeroes=0;
    unsigned areaEnter=0, areaSpecial=0, areaPreExit=0, areaPostExit=0, areaExit=0;
    unsigned joined=0, departed=0, heartbeats=0, autosaveRequests=0;
    unsigned perceptionChecks=0, appearances=0, disappearances=0;
    unsigned spawns=0;
    unsigned placeableChanges=0;
};

// Executes one gameplay session. The renderer and its GXM context stay on
// the owner thread. The loader stages only one target's immutable data.
class Session {
    friend std::uint32_t checkpoint::snapshot(const Session &,unsigned);
    friend class Play;
    friend class checkpoint::EntryCodec;
public:
    explicit Session(Files files);
    const Creator *creator() const { return opening ? &opening->menu : nullptr; }
    const creation::Profile *character() const { return profile ? &*profile : nullptr; }
    const campaign::Snapshot &party() const { return files.party; }
    void creationKey(ui::Panel::Key key);
    void creationFrame(Renderer &renderer, Frame &frame, unsigned width, unsigned height,
                       const Input &look={});
    bool busy() const { return bool(pending); }
    bool ready() const { return pending && pending->loader->ready(); }
    const Progress &stats() const { return totals; }
    const world::Area &area() const { return active; }
    const Scene &scene() const;
    // Gameplay and scripts read fixed-step state, including while an
    // interpolated frame is being presented.
    std::optional<campaign::ScriptLocation> location(unsigned id) const;
    unsigned leaderId() const { return files.party.party.front().id; }
    unsigned controlled() const;
    bool canSelectParty(unsigned id) const;
    bool selectParty(unsigned id,bool add=false);
    bool cycleParty(int step);
    const campaign::FollowerApproval *approval(unsigned id) const;
    const campaign::Quickslots *quickslots(unsigned id) const
    {
        const auto it=progression.quickslots.find(id);
        return it==progression.quickslots.end() ? nullptr : &it->second;
    }
    std::size_t pendingEvents() const { return posted.size(); }
    const campaign::TravelState &travel() const { return map; }
    const std::vector<campaign::StoryEvent> &story() const { return progression.story; }
    bool partySelection() const { return picker; }
    const auto &popups() const { return requests; }
    const std::string &lastError() const { return failure; }
    bool paused() const { return panel.active(); }
    int mode() const { return gameMode; }
    const ui::Panel &activePanel() const { return panel; }
    bool conversing() const { return talking.has_value(); }
    unsigned conversationOwner() const { return talking ? talking->speaker : world::unknown; }
    std::optional<int> balance() const { return files.party.money; }
    const campaign::Inventory *inventory() const
    {
        if (files.saved && files.saved->inventory) return &*files.saved->inventory;
        return files.createdInventory ? &*files.createdInventory : nullptr;
    }
    const campaign::Inventory *placedInventory() const;
    void pause();
    void press(ui::Panel::Key key);
    void overlay(Frame &frame) const { panel.draw(frame); }
    const GameRandom &stream() const { return random; }
    // Returns false when a recoverable load fails and the original scene
    // remains usable. A renderer allocation failure can require a reload.
    bool finish(Renderer &renderer);
    void tick(Input controls, Physics::Clock clock=nullptr);
    void prepare(Frame &frame, unsigned width, unsigned height, float fraction);
    const char *message() const { return messageTicks ? notice : nullptr; }

    struct Target {
        unsigned index;
        float distance;
        bool inReach, visible;
    };
    std::optional<Target> nearest() const;
    std::string interactionHint() const;
    std::optional<Vec3> lootPosition(unsigned index) const;
    bool incapacitated(unsigned id) const;
    std::optional<float> health(unsigned id) const;
    std::optional<float> experience(unsigned id) const;
    bool capturedOnDeath() const { return deathCaptured; }
    unsigned deathHint() const { return deathHintRef; }
    // Position of a visible party member or a uniquely bound resident.
    std::optional<Vec3> speakerPosition(unsigned index) const;
    // Submit a use by index within the active area. This still checks range,
    // visibility, action and the original compiled script. No travel by tag.
    bool use(unsigned index, unsigned slot = 0);
    // A controller and the recorded-input host use the same action path.
    // Candidates use live actor IDs, current groups and saved equipment.
    std::vector<Target> opponents();
    std::optional<unsigned> attackTarget();
    void combatOverlay(Frame &frame);
    bool attack(unsigned index);
    const Orders &actorOrders() const { return commands; }

private:
    struct Opening {
        creation::Rules rules;
        Creator menu;
        creation::ObjectIds ids;
        std::optional<campaign::CreationState> actor;
        std::vector<campaign::PoolMember> pool;
        std::string preview;
        std::unique_ptr<Scene> model;
        explicit Opening(const Files &files);
    };
    std::unique_ptr<Opening> opening;
    std::optional<creation::Profile> profile;
    std::optional<creation::Draft> acceptedDraft;
    bool slotsEnabled=false;
    bool leaving=false; // Only while retiring the current area's event receivers.
    AvatarSelection avatar;
    unsigned playerId=world::unknown;
    campaign::AreaContext openingContext();
    void beginGame();
    void confirmHero(const creation::Draft &draft,bool deferScene=false);
    void registerParty();
    void arrive();
    void leaveArea();
    campaign::AreaEvent modeEvent(int next,int previous) const;
    void setAreaMode(int next);
    void sendArea(const campaign::Signal &);
    struct State {
        unsigned id = world::unknown;
        std::map<unsigned, unsigned> ids, states, interactive, active;
        std::map<unsigned,int> trapDetections;
        std::map<unsigned,campaign::PlaceableHealth> placeableHealth;
        std::map<unsigned,campaign::AbilityVolume> volumes;
        std::map<unsigned,Vec3> positions;
        std::set<unsigned> awakened;
        std::map<unsigned, campaign::Locals> locals;
        std::map<unsigned, bool> plotGivers;
        campaign::Teams teams;
        std::optional<campaign::Inventory> equipment;
        campaign::PerceptionState perception;
        // A body bag references the original creature's drops. Keep its
        // world position separate from the corpse's animation or decay.
        std::map<unsigned,campaign::ScriptLocation> bodyBags;
        std::map<unsigned,int> decayDelays;
        std::map<std::pair<campaign::AreaAudioChange::Kind,std::string>,int> audio;
        campaign::AtmosphereOverrides atmosphere;
        bool registered=false;
    };
    struct Staging {
        world::Area target;
        std::string waypoint;
        world::Object entry;
        bool overrideEntry = false;
        std::map<unsigned,unsigned> savedIds;
        unsigned savedArea=world::unknown;
        std::optional<campaign::Inventory> equipment;
        std::unique_ptr<AreaLoader> loader;
        campaign::AreaEffects effects;
        Orders::Update commands;
        unsigned owner = world::unknown;
    };
    Files files;
    GameRandom random;
    world::Area active;
    std::unique_ptr<Scene> current;
    bool finishTransition(Renderer *renderer,checkpoint::Arrival *capture=nullptr);
    void refuseTransition();
    std::unique_ptr<Staging> pending;
    campaign::ScriptObject module;
    std::map<std::string, State> states;
    struct Trigger {
        unsigned index;
        float minX, minY, maxX, maxY;
        bool inside;
    };
    // Equal deadlines keep the original script's insertion order.
    std::multimap<std::uint64_t,campaign::Signal> posted;
    std::vector<Trigger> zones;
    std::vector<campaign::PopupRequest> requests;
    std::map<unsigned,std::size_t> mapDefinitions;
    enum class Menu { none, pause, roster, picker, atlas, travel, message, answers, info,
                      inventoryIndex, inventoryList, inventoryDetail,
                      speech, responses, readResponse, attackTargets, defeat,
                      journal, journalEntry };
    ui::Panel panel;
    Menu menu=Menu::none;
    std::vector<unsigned> choices;
    std::optional<campaign::LoadHint> hint;
    struct Exchange {
        unsigned speaker, target;
        campaign::Conversation cursor;
    };
    std::optional<Exchange> talking;
    std::optional<campaign::DialogRequest> requestedDialog;
    std::set<unsigned> seen;
    unsigned selectedResponse=~0u;
    std::size_t bagPage{}, bagSelection{};
    std::map<unsigned,campaign::ScriptObject> persistent;
    // Party actors can receive SetInteractive without an area placement.
    // Only store explicit overrides. Older saves may lack the original flag.
    std::map<unsigned,bool> partyInteraction;
    std::set<unsigned> reserved;
    std::map<unsigned,unsigned> instances;
    // Area object index to active roster slot for recruited placements.
    std::map<unsigned,unsigned> partyPlacements;
    struct Heartbeat { float period,elapsed; };
    std::map<unsigned,Heartbeat> heartbeats;
    std::map<unsigned,int> packages,aiLevels;
    std::set<unsigned> changedScripts;
    std::set<unsigned> spawned;
    std::set<unsigned> weaponTrails;
    std::optional<std::vector<unsigned>> selection;
    std::optional<int> decayMs;
    void checkFollowers(const campaign::AreaEffects &effects) const;
    std::vector<unsigned> recruitModels(const campaign::PartyUpdate &) const;
    void moveFollowers(const campaign::PartyUpdate &next);
    void updateFollowers(const campaign::AreaEffects &effects);
    void advanceHeartbeats();
    unsigned renderedPartySize() const;
    std::optional<unsigned> partySlot(unsigned id) const;
    std::map<unsigned,unsigned> residents;
    std::map<unsigned,campaign::ScriptObject> liveObjects;
    campaign::NamedObjects tags;
    campaign::TravelState map;
    campaign::Hostility hostility;
    campaign::Progression progression;
    Orders commands;
    campaign::CombatState combat;
    struct Posture {
        campaign::HandPosture hands;
        bool combatTrees=false;
    };
    std::map<unsigned,Posture> postures;
    std::optional<float> leaderTurn;
    int gameMode=0, previousMode=0;
    bool deathCaptured{};
    unsigned deathHintRef{~0u};
    std::map<unsigned,unsigned> regenerationMs;
    bool replayingLegacyTick{};
    std::optional<int> nextMode;
    std::deque<int> modeRequests;
    std::deque<unsigned> storeRequests;
    struct Missile {
        unsigned area;
        campaign::ScriptObject object;
        Arrow arrow;
        std::optional<campaign::HomingProjectile> script;
        std::optional<campaign::Signal> impact;
    };
    std::map<unsigned,Missile> missiles;
    VisualRandom visual;
    std::optional<campaign::PropertyState> statistics;
    campaign::PlotState livePlots;
    unsigned floatSeed{};
    unsigned awaySeed{}; // ChooseAwayGoal has its own random stream.
    unsigned nextEffectId=1;
    std::vector<campaign::MinimapLink> minimapLinks;
    int pickerStatus{};
    bool picker=false;
    std::uint64_t ticks=0;
    unsigned nextId = 0;
    Progress totals;
    std::string failure;
    char notice[80]{};
    unsigned messageTicks = 0;

    unsigned allocate();
    void reserveSavedIds();
    const campaign::Actor *actor(unsigned id) const;
    const campaign::Inventory *equipmentFor(unsigned id) const;
    void prepareActors(Staging &load,const std::string &resource,unsigned partySize);
    std::vector<unsigned> effectOwners(unsigned creator) const;
    std::optional<float> currentHealth(const campaign::AreaContext &read,unsigned id) const;
    std::optional<bool> alive(const campaign::AreaContext &read, unsigned id) const;
    std::string name() const;
    unsigned live(unsigned index);
    void createMaps();
    void activate();
    const campaign::ScriptObject *lookup(unsigned id);
    void populate(campaign::AreaContext &c);
    std::vector<unsigned> search(const campaign::NearestQuery &query) const;
    void crossings();
    void deliver();
    bool roomsVisible(unsigned observer,unsigned target) const;
    campaign::ScriptVector formationPosition(unsigned actor,unsigned slot,
                                              const campaign::ScriptLocation &anchor) const;
    Vec3 leaderDirection{};
    void advancePerception();
    void advanceRegeneration();
    void spawnAreaCreatures();
    void actorEvent(unsigned id,campaign::AreaEvent event);
    void validateVolumes(const campaign::AreaEffects &);
    void applyVolumes(const campaign::AreaEffects &);
    void updateVolumes(bool scan=true);
    void volumeEvent(unsigned id,const campaign::AreaEvent &);
    std::optional<MotionActor> animationActor(unsigned id) const;
    unsigned appearanceOf(unsigned id) const;
    std::optional<campaign::EffectClip> effectClip(unsigned id,int row,unsigned partner) const;
    campaign::GroupMember membership(const campaign::AreaContext &ctx,unsigned id) const;
    std::optional<Target> opponent(const campaign::AreaContext &ctx,
                                   const campaign::AttackSetup &weapon,unsigned index) const;
    void targetMenu();
    void advanceCommands(Input &input,Input &leaderInput);
    void updateOrder(unsigned id,Input &input);
    void advanceAttack(unsigned id,Input &input);
    void advanceAbility(unsigned id,Input &input);
    void swingEvents(unsigned id, MotionActor actor);
    void rangedEvents(unsigned id,MotionActor actor,Input &input,unsigned castAnimation=0);
    void checkBow(MotionActor actor) const;
    void checkCastMotion(MotionActor actor,unsigned clip,int ability) const;
    void applyProjectiles(campaign::AreaEffects &effects);
    void advanceMissiles();
    void releaseHeld(unsigned id,bool interrupted);
    std::optional<campaign::ScriptVector> aimPoint(unsigned id) const;
    void finishOrder(unsigned id,int result);
    void deferOrder(unsigned id,const char *reason);
    unsigned resolveAnimation(MotionActor actor,unsigned row,unsigned partnerAppearance=~0u) const;
    void advanceEffect(unsigned id,RunningOrder &action,MotionActor actor);
    void advanceAnimation(unsigned id,RunningOrder &action,MotionActor actor);
    void advanceTransition(unsigned id,RunningOrder &action,MotionActor actor);
    void advanceDeathblow(unsigned id,RunningOrder &action,Input &input);
    campaign::CombatPose combatPose(unsigned id,const campaign::AreaEffects &pending);
    Posture posture(unsigned id) const;
    void advanceWeapon(unsigned id,RunningOrder &action,MotionActor actor);
    void updatePostures(const campaign::AreaEffects &effects);
    void advanceMove(unsigned id,RunningOrder &action,Input &input);
    void advancePath(unsigned id,RunningOrder &action,Input &input);
    struct Body {
        MotionActor rig;
        Vec3 feet;
        float height, radius, yaw;
        unsigned placement() const {
            return rig.role==MotionActor::Role::resident ? rig.index : world::unknown;
        }
    };
    std::optional<Body> body(unsigned id) const;
    std::optional<campaign::ScriptVector> awayGoal(const Body &,campaign::ScriptVector target,float distance);
    bool visible(const Body &from,const Body &to) const;
    bool turnActor(const Body &actor,float yaw,Input &input);
    void approach(unsigned id,const Body &actor,Vec3 goal,float gap,Input &input);
    std::vector<unsigned> commandActors;
    void refreshMenu();
    bool talks(unsigned index) const;
    bool takeLoot(unsigned index);
    void applyDeath(const campaign::AreaEffects &);
    void refreshDeathController(unsigned id);
    bool startConversation(unsigned index);
    campaign::DialogNearest dialogLookup() const;
    void converse(Exchange next,campaign::DialogTurn turn);
    void commitTurn(Exchange next,campaign::DialogTurn turn);
    void speech();
    void responses();
    void selectResponse(unsigned id);
    void journalMenu();
    void journalText(unsigned entry);
    bool hasJournal() const;
    void partyMenu(bool picking);
    void inventoryMenu(std::size_t selected);
    void itemList(std::size_t page,std::size_t selected);
    void itemDetails(std::size_t selected);
    std::string itemName(const campaign::InventoryItem &item) const;
    void destinations(bool travel);
    void chooseDestination(unsigned id);
    void answer(unsigned slot);
    void reply(campaign::AreaEvent event);
    std::string label(unsigned id, std::string_view fallback) const;
    std::string dialogueText(unsigned ref, std::string_view fallback) const;
    std::string displayName(unsigned id, std::string_view fallback) const;
    void deselectParty(unsigned id);
    void applySelection(std::vector<unsigned> ids,bool direct,bool notify);
    void validate(unsigned index, campaign::AreaEffects &effects);
    Scene::ResidentChanges actorsToChange(const campaign::AreaEffects &effects) const;
    unsigned positionModel(unsigned id) const;
    Scene::ResidentPositions positionsToChange(const campaign::AreaEffects &effects) const;
    Scene::ResidentWakes wakesToChange(const campaign::AreaEffects &effects) const;
    Scene::PlaceableChanges objectsToChange(unsigned owner, const campaign::AreaEffects &effects) const;
    bool dispatch(unsigned index, campaign::AreaEffects effects);
    bool dispatch(unsigned index, campaign::AreaEffects &&effects,unsigned dialogOwner);
    void say(const char *text);
    void stage(const std::string &key, const std::string &tag,
               campaign::AreaEffects effects, unsigned owner);
    campaign::AreaContext context(unsigned owner);
    Target measure(unsigned index) const;
    void apply(unsigned owner, campaign::AreaEffects effects, Orders::Update edits);
    bool offered(const world::Object &object, unsigned slot) const;
};
} // namespace dao::vita::adventure
