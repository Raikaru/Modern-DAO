#pragma once
#include "assets.h"
#include "follower.h"
#include "local_path.h"
#include "skinning/skinning.h"
#ifdef DAO_AREA_PARALLEL_SKINNING
#include "skinning/pair.h"
#endif
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace dao::vita {
namespace world { class Area; }
struct Input {
    float right = 0, forward = 0, lookX = 0, lookY = 0, zoom = 0;
    bool inspect = false, reset = false, order = false;
    // A stationary command can turn the actor independently of the camera.
    std::optional<float> face{};
};

struct SceneStats {
    unsigned visible = 0, culled = 0, cells = 0, visited = 0;
    unsigned playerDraws = 0, triangles = 0;
    unsigned companionDraws = 0, companionMoves = 0, companionBlocked = 0;
    unsigned residents = 0, residentDraws = 0, residentUpdates = 0;
    unsigned residentActors = 0; // independent visible placements, including shared rigs
    float companionTravelled = 0;
    unsigned moves = 0, blocked = 0;
    float travelled = 0;
};

struct WalkCacheStats {
    std::size_t bytes = 0;
    std::uint64_t hits = 0, misses = 0;
    unsigned meshes = 0, eligible = 0;
};

class Scene {
public:
    static constexpr float walkSpeed=2.85f;
    static constexpr float stepDistance=walkSpeed*(1.f/30);
    Scene(AssetPack pack, Renderer &renderer, unsigned maxActors = Population::capacity,
          const world::Area *placements = nullptr);
    // Build collision, check the spawn and derive render data without
    // disturbing a live GPU scene. Call upload once after staging succeeds.
    explicit Scene(AssetPack pack, unsigned maxActors = Population::capacity,
                   const world::Area *placements = nullptr,
                   const std::vector<unsigned> &nonBlocking = {});
    void upload(Renderer &renderer);
    void reset();
    void tick(Input input, Physics::Clock clock = nullptr, float movementRate = 1.f);
    // Interpolate only what is drawn. A second view of a tick must never
    // advance gameplay, resolve another collision or consume a command.
    void prepare(Frame &frame, unsigned width, unsigned height, float fraction = 1.f);
    const Physics &physics() const { return *world; }
    const AssetPack &pack() const { return assets; }
    const SceneStats &stats() const { return counts; }
    // Cumulative over the lifetime of this scene, including reset poses.
    WalkCacheStats walkCacheStats() const;
    std::size_t walkCacheBytes() const { return walkCacheStats().bytes; }
    unsigned partySize() const { return 1+unsigned(followers.size()); }
    // Keep stable slots when changing the party member under direct control.
    void focusParty(unsigned slot);
    unsigned focusedParty() const { return focus; }
    bool hasCompanion() const { return !followers.empty(); }
    const Follower &companion() const { return followers.at(0); }
    // Party positions are simulation endpoints. Slot zero is the leader.
    Vec3 partyFeet(unsigned slot) const { return slot ? followers.at(slot-1).feet() : world->feet(); }
    float partyYaw(unsigned slot) const { return slot ? followers.at(slot-1).yaw() : facing; }
    // Applied on the next tick if that follower remains stationary.
    bool faceParty(unsigned slot, Vec3 target);
    // Runtime recruits keep their placement, model, motion clock and
    // campaign identity. The session owns inventory and script state.
    bool promoteResident(unsigned index);
    bool demoteResident(unsigned index);
    // Replace the ordered resident portion of the party. Saved followers
    // stay in their original slots. Any unsupported placement rejects all.
    bool setRecruits(const std::vector<unsigned> &indices);
    unsigned partyResident(unsigned slot) const;
    // Live follower slots include both saved party rigs and promoted
    // residents. The leader occupies slot zero and uses pack().header.
    const PartyMember &followerRecord(unsigned slot) const;
    // Run a follower command before tick(). A submitted step owns that
    // tick even if blocked. A zero displacement holds while another
    // command executes. Formation resumes with the next unclaimed tick.
    PlayerStep stepPartyFrom(unsigned slot, Vec3 feet, float dx, float dy) const;
    PlayerStep movePartyMember(unsigned slot, float dx, float dy, bool run = false);
    // Collision-supported position, including vertical ground correction.
    // A capped or unsupported resident has no live placement.
    std::optional<Vec3> residentFeet(unsigned index) const;
    std::optional<float> residentYaw(unsigned index) const;
    // Turn one active placement in radians, preserving its supported feet.
    bool setResidentYaw(unsigned index, float radians);
    bool faceResident(unsigned index, Vec3 target);
    // Preview and commit share world, door, party and self-exclusion rules.
    // Submit XY displacement in metres before tick, in command order.
    bool canStandResident(unsigned index, Vec3 target) const;
    PlayerStep stepResidentFrom(unsigned index, Vec3 feet, float dx, float dy) const;
    // Run selects a visual gait only. The caller supplies the actual travel.
    PlayerStep moveResident(unsigned index, float dx, float dy, bool run = false);
    // Follow a campaign command one tick at a time. The caller supplies
    // the permitted travel in metres after its speed and reach checks.
    PlayerStep moveToward(MotionActor actor, Vec3 goal, float distance, bool run = false);
    bool moving(MotionActor actor) const;
    // Death removes the movement obstacle, while the script object,
    // final animation and inventory remain present until decay.
    bool setControllerReleased(MotionActor actor, bool released);
    bool controllerReleased(MotionActor actor) const;
    // A statue keeps its current pose, collision and identity. Ordinary
    // movement and action clocks resume only when the script releases it.
    bool isStatue(MotionActor actor) const;
    bool setStatue(MotionActor actor, bool enabled);
    // ExecuteEffect may pause the pose independently of a script statue.
    // Releasing either hold leaves the other one in force.
    bool pauseMotion(MotionActor actor, bool paused);
    bool motionPaused(MotionActor actor) const;
    // Select preconverted visuals only. Inventory and command ordering
    // are owned by the campaign, independently of the available rig.
    bool setWeaponSet(MotionActor actor, unsigned set);
    unsigned weaponSet(MotionActor actor) const;
    bool animationActive(MotionActor actor, unsigned animationRow) const;
    // True only on the last fixed tick of the requested non-looping action.
    bool motionEnding(MotionActor actor, unsigned animationRow) const;
    // Entries are (resident index, active) in script order. Only the final
    // value for each actor matters. A failed batch changes no resident.
    using ResidentChange = std::pair<unsigned,bool>;
    using ResidentChanges = std::vector<ResidentChange>;
    bool canSetResidentsActive(const ResidentChanges &changes, unsigned *refused = nullptr) const;
    bool setResidentsActive(const ResidentChanges &changes, unsigned *refused = nullptr);
    bool canSetResidentActive(unsigned index, bool active) const;
    bool setResidentActive(unsigned index, bool active);
    // Explicit script positions apply in order. Safe searches project
    // onto reachable ground. A miss leaves the existing position alone.
    struct ResidentPosition {
        unsigned index;
        Vec3 feet;
        std::optional<float> yaw{};
        bool search = false;
    };
    using ResidentPositions = std::vector<ResidentPosition>;
    std::optional<Vec3> resolveResidentPosition(const ResidentPosition &position,
                                                const ResidentPositions &pending = {}) const;
    bool canSetResidentPositions(const ResidentPositions &, unsigned *refused = nullptr) const;
    bool setResidentPositions(const ResidentPositions &, unsigned *refused = nullptr);
    // Removing simulated death restores a standing controller on the
    // same placement. Real corpses cannot be revived by this operation.
    using ResidentWakes = std::vector<unsigned>;
    bool isResidentProne(unsigned index) const;
    bool wakeResident(unsigned index);
    // Visual one-shots. Durations are seconds. Zero requests the authored
    // duration on play and indicates an unavailable clip on lookup.
    float motionDuration(MotionActor actor, Motion action) const;
    float motionDuration(MotionActor actor, std::string_view name) const;
    // Paired effects and deathblows can apply the partner's sync tree.
    // Omit the APR row to select the ordinary weapon or body track.
    float motionDuration(MotionActor actor, unsigned animationRow, unsigned partnerAppearance = ~0u) const;
    MotionEvents motionEvents(MotionActor actor, Motion action) const;
    MotionEvents motionEvents(MotionActor actor, std::string_view name) const;
    MotionEvents motionEvents(MotionActor actor, unsigned animationRow, unsigned partnerAppearance = ~0u) const;
    bool hasMotion(MotionActor actor, Motion action) const { return motionDuration(actor,action)>0; }
    bool hasMotion(MotionActor actor, std::string_view name) const { return motionDuration(actor,name)>0; }
    bool hasMotion(MotionActor actor, unsigned animationRow, unsigned partnerAppearance = ~0u) const {
        return motionDuration(actor,animationRow,partnerAppearance)>0;
    }
    bool playMotion(MotionActor actor, Motion action, float seconds = 0);
    bool playMotion(MotionActor actor, std::string_view name, float seconds = 0);
    bool playMotion(MotionActor actor, unsigned animationRow, float seconds = 0, bool loop = false,
                    unsigned partnerAppearance = ~0u);
    void stopMotion(MotionActor actor);
    unsigned modelLod(MotionActor actor) const;
    // Placeables use authored ARE record numbers, independent of the
    // session's transient live object IDs and the actor roster indices.
    struct PlaceableChange {
        unsigned record;
        std::optional<unsigned> state;
        std::optional<bool> active;
        // A destroyed object can remain visible and lootable until its animation ends.
        bool clearCollision{};
    };
    using PlaceableChanges = std::vector<PlaceableChange>;
    bool hasPlaceable(unsigned record) const;
    std::vector<Vec3> placeableUsePoints(unsigned record) const;
    // A resident source ignores its own collider. The selected target's
    // collider can terminate the sight line. Both slots index placements.
    bool interactionVisible(Vec3 start, Vec3 delta, unsigned record, unsigned targetSlot = ~0u,
                            unsigned sourceSlot = ~0u) const;
    bool canApplyChanges(const ResidentChanges &, const PlaceableChanges &,
                         unsigned *refusedResident = nullptr, unsigned *refusedRecord = nullptr,
                         const ResidentPositions &positions = {}, const ResidentWakes &wakes = {}) const;
    bool applyChanges(const ResidentChanges &, const PlaceableChanges &,
                      unsigned *refusedResident = nullptr, unsigned *refusedRecord = nullptr,
                      const ResidentPositions &positions = {}, const ResidentWakes &wakes = {});
    bool setPlaceableState(unsigned record, unsigned state);
    bool setPlaceableActive(unsigned record, bool active);
    const char *message() const { return messageTime > 0 ? notice : ""; }
    Vec3 camera() const { return eye; }
    float heading() const { return yaw; }
    float leaderFacing() const { return facing; }
    std::uint64_t physicsUs() const { return lastPhysics; }

private:
    struct Cell {
        Vec3 center{};
        float radius = 0;
        std::vector<unsigned> objects;
    };
    struct Animated {
        skinning::BindPose bind;
#ifdef DAO_AREA_WALK_CACHE_MIB
        skinning::WalkCache walk;
#endif
        std::vector<Vertex> result;
        std::uint32_t revision = 0;
        int resident = -1;
        unsigned motionOffset = 0;
    };
    enum class Hold : std::uint8_t { statue = 1, effect = 2 };
    bool poseHeld(MotionActor actor) const;
    bool holdPose(MotionActor actor, Hold reason, bool enabled);
    struct Playback {
        unsigned firstMesh = ~0u, track = ~0u, started = 0;
        unsigned walk = ~0u, run = ~0u, sampledTrack = ~0u;
        unsigned standingIdle = ~0u, stood = 0;
        float seconds = 0, sampled = -1;
        bool loop = false, hasAlternate = false, alternate = false;
        bool released = false;
        std::uint8_t holds = 0;
        // An engaged value of ~0u holds the ordinary idle or party pose.
        std::optional<unsigned> heldTrack;
        std::vector<Vertex> vertices;
    };
    std::vector<Playback> playback;
    void initMotions();
    unsigned motionSlot(MotionActor actor) const;
    const std::vector<unsigned> &motionParts(unsigned slot) const;
    unsigned motionIndex(unsigned slot, Motion action, std::string_view name, unsigned row = ~0u,
                         unsigned partnerAppearance = ~0u) const;
    void prepareMotion(unsigned slot);
    bool startMotion(unsigned slot, unsigned track, float seconds, bool loop = false);
    std::pair<unsigned,float> motionSample(unsigned slot, float fraction) const;
    const Vertex *motionVertices(unsigned slot, unsigned mesh, float fraction);
    struct Visible {
        unsigned index, mesh;
        float distance2;
        unsigned object;
    };
    void partition();
    struct Cycle {
        float walk = 0, blend = 0;
        bool advance(float stride, const Header &h);
        skinning::WalkPhase phase(const Header &h) const;
    };
    using PartyCycles = std::array<Cycle,PartyRoster::capacity>;
    using PartyMask = std::array<bool,PartyRoster::capacity>;
    void updatePartyPose(const PartyCycles &cycles, const PartyMask &moved);
#ifdef DAO_AREA_INTERPOLATED_POSES
    void renderPartyPose(float fraction, const PartyMask &visible);
    PartyCycles previousCycles{}, displayedCycles{};
#endif
    void animate(const Cycle &cycle, unsigned slot);
    void samplePalette(const Cycle &cycle, unsigned first, unsigned end);
    void poseParts(const Cycle &cycle, const std::vector<unsigned> &parts,
                   unsigned first, unsigned end, bool local);
    struct Visitor {
        std::vector<unsigned> parts;
        gfx::Matrix model{};
        GroundContact ground{};
        collision::BodyId body = collision::noBody;
        bool prone = false, simulated = false, active = false;
        bool supported() const { return prone || body!=collision::noBody; }
        unsigned sampled = 0;
        std::uint32_t roomMask = 0;
        float yaw = 0, previousYaw = 0;
        Vec3 previousFeet{};
        GroundContact previousGround{};
        std::uint32_t previousRooms = 0;
        bool pending = false, pendingMove = false, changed = false, moved = false;
        bool pendingRun = false, running = false;
        unsigned movementStart = 0;
        unsigned partySlot = 0; // Zero while controlled as a resident.
        gfx::Matrix display{};
        void beginChange();
    };
    bool crossesParty(Vec3 start, Vec3 end, port::physics::Capsule cap, unsigned self = ~0u) const;
    PlayerStep applyResidentStep(unsigned index, Vec3 origin, PlayerStep step, bool run);
    PlayerStep applyPartyStep(unsigned slot, PlayerStep step, bool run);
    std::vector<LocalPath> paths;
    void support(Visitor &v, Vec3 feet, float radius);
    void followResident(unsigned slot, bool moved, bool run = false);
    using ResidentPlan = std::array<bool,ScenePopulation::capacity>;
    struct PlannedPosition {
        Vec3 feet;
        std::optional<float> yaw;
        bool wake = false;
    };
    using PositionPlan = std::array<std::optional<PlannedPosition>,ScenePopulation::capacity>;
    bool needsController(unsigned index, const PositionPlan *positions) const;
    bool clearOfActors(unsigned index, Vec3 feet, const ResidentPlan &active,
                       const PositionPlan *positions, bool checkFollower = true) const;
    bool planResidents(const ResidentChange *changes, std::size_t count, ResidentPlan &target,
                       unsigned *refused, bool checkFollower = true,
                       const PositionPlan *positions = nullptr) const;
    void applyPositions(const PositionPlan &positions, const ResidentPlan &target);
    void applyResidents(const ResidentPlan &target, bool animate);
    struct PlaceableState {
        unsigned state = 0;
        bool active = false;
        bool clearCollision = false;
    };
    struct Placeable {
        collision::BodyId body = collision::noBody;
        PlaceableState current;
        unsigned from = 0, started = 0;
        gfx::Matrix root{};
    };
    using PlaceablePlan = std::vector<PlaceableState>;
    unsigned placeableIndex(unsigned record) const;
    void installPlaceables(const world::Area *placements, const std::vector<unsigned> &nonBlocking);
    bool planPlaceables(const PlaceableChanges &, PlaceablePlan &, unsigned *refusedRecord) const;
    bool checkPlaceables(const PlaceablePlan &, const ResidentPlan &,
                        unsigned *refusedResident, unsigned *refusedRecord, bool staging = false,
                        const PositionPlan *positions = nullptr) const;
    bool planPositions(const ResidentPositions &, const ResidentChanges &, const PlaceablePlan &,
                       PositionPlan &, unsigned *refused, bool requireLast = false) const;
    bool planWakes(const ResidentWakes &, PositionPlan &, unsigned *refused) const;
    bool planChanges(const ResidentChanges &, const PlaceableChanges &, const ResidentPositions &,
                     const ResidentWakes &, ResidentPlan &, PlaceablePlan &, PositionPlan &,
                     unsigned *, unsigned *) const;
    void applyPlaceables(const PlaceablePlan &, bool animate);
    bool blocks(unsigned index, PlaceableState state) const;
    gfx::Matrix placeableModel(unsigned index, unsigned instance, float fraction) const;
    std::vector<Placeable> placed;
    void populate(const world::Area *placements);
    void sampleResident(unsigned i);
    void updateCamera(bool findClearView = false);
    void inspect();
    struct FollowerView {
        Vec3 feet{};
        float facing = 0;
        GroundContact ground{};
    };
    struct View {
        Vec3 feet, eye, ahead;
        float yaw, pitch, facing;
        GroundContact leaderGround;
        std::uint32_t rooms;
        bool firstPerson;
        std::array<FollowerView,PartyRoster::capacity-1> followers{};
    };
    View currentView() const;
    View renderView(float fraction) const;
    View previous{};
    AssetPack assets;
    std::unique_ptr<Physics> world;
    std::vector<Cell> cells;
    std::vector<Animated> avatar;
    std::vector<Palette> pose;
#ifdef DAO_AREA_PARALLEL_SKINNING
    std::unique_ptr<skinning::Pair> partySkinning;
#endif
    std::array<std::vector<unsigned>,PartyRoster::capacity> partyParts;
    std::vector<Follower> followers;
    std::vector<unsigned> recruits;
    unsigned actorLimit;
    std::vector<Visitor> visitors;
    unsigned drawSlots = 0;
    unsigned ticks = 0, lastIdleUpdate = 0;
    PartyCycles cycles{};
    PartyMask partyMoved{};
    std::array<std::optional<float>,PartyRoster::capacity> partyTurn{};
    std::vector<Visible> opaque, alpha;
    SceneStats counts;
    Vec3 eye{}, ahead{};
    float yaw = 0, facing = 0, pitch = 0, distance = 0;
    bool firstPerson = false;
    std::uint32_t visibleRooms = ~0u;
    Vec3 lastRoomCheck{};
    unsigned focus{};
    GroundContact leaderGround{};
    std::array<GroundContact,PartyRoster::capacity-1> followerGround{};
    std::uint64_t lastPhysics = 0;
    unsigned messageTime = 0;
    char notice[80]{};
};
} // namespace dao::vita
