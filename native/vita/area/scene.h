#pragma once
#include "assets.h"
#include "follower.h"
#include "skinning/skinning.h"
#ifdef DAO_AREA_PARALLEL_SKINNING
#include "skinning/pair.h"
#endif
#include <array>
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
                   const world::Area *placements = nullptr);
    void upload(Renderer &renderer);
    void reset();
    void tick(Input input, Physics::Clock clock = nullptr);
    // Interpolate only what is drawn. A second view of a tick must never
    // advance gameplay, resolve another collision or consume a command.
    void prepare(Frame &frame, unsigned width, unsigned height, float fraction = 1.f);
    const Physics &physics() const { return *world; }
    const AssetPack &pack() const { return assets; }
    const SceneStats &stats() const { return counts; }
    // Cumulative over the lifetime of this scene, including reset poses.
    WalkCacheStats walkCacheStats() const;
    std::size_t walkCacheBytes() const { return walkCacheStats().bytes; }
    bool hasCompanion() const { return actorLimit && assets.hasCompanion(); }
    const Follower &companion() const { return ally; }
    // Collision-supported position, including vertical ground correction.
    // A capped or unsupported resident has no live placement.
    std::optional<Vec3> residentFeet(unsigned index) const;
    // Entries are (resident index, active) in script order. Only the final
    // value for each actor matters. A failed batch changes no resident.
    using ResidentChange = std::pair<unsigned,bool>;
    using ResidentChanges = std::vector<ResidentChange>;
    bool canSetResidentsActive(const ResidentChanges &changes, unsigned *refused = nullptr) const;
    bool setResidentsActive(const ResidentChanges &changes, unsigned *refused = nullptr);
    bool canSetResidentActive(unsigned index, bool active) const;
    bool setResidentActive(unsigned index, bool active);
    // Visual one-shots. Durations are seconds. Zero requests the authored
    // duration on play and indicates an unavailable clip on lookup.
    float motionDuration(MotionActor actor, Motion action) const;
    float motionDuration(MotionActor actor, std::string_view name) const;
    float motionDuration(MotionActor actor, unsigned animationRow) const;
    MotionEvents motionEvents(MotionActor actor, Motion action) const;
    MotionEvents motionEvents(MotionActor actor, std::string_view name) const;
    MotionEvents motionEvents(MotionActor actor, unsigned animationRow) const;
    bool hasMotion(MotionActor actor, Motion action) const { return motionDuration(actor,action)>0; }
    bool hasMotion(MotionActor actor, std::string_view name) const { return motionDuration(actor,name)>0; }
    bool hasMotion(MotionActor actor, unsigned animationRow) const { return motionDuration(actor,animationRow)>0; }
    bool playMotion(MotionActor actor, Motion action, float seconds = 0);
    bool playMotion(MotionActor actor, std::string_view name, float seconds = 0);
    bool playMotion(MotionActor actor, unsigned animationRow, float seconds = 0);
    void stopMotion(MotionActor actor);
    unsigned modelLod(MotionActor actor) const;
    // Placeables use authored ARE record numbers, independent of the
    // session's transient live object IDs and the actor roster indices.
    struct PlaceableChange {
        unsigned record;
        std::optional<unsigned> state;
        std::optional<bool> active;
    };
    using PlaceableChanges = std::vector<PlaceableChange>;
    bool hasPlaceable(unsigned record) const;
    std::vector<Vec3> placeableUsePoints(unsigned record) const;
    // The selected object's own collider can terminate the sight line.
    bool interactionVisible(Vec3 start, Vec3 delta, unsigned record, unsigned slot = ~0u) const;
    bool canApplyChanges(const ResidentChanges &, const PlaceableChanges &,
                         unsigned *refusedResident = nullptr, unsigned *refusedRecord = nullptr) const;
    bool applyChanges(const ResidentChanges &, const PlaceableChanges &,
                      unsigned *refusedResident = nullptr, unsigned *refusedRecord = nullptr);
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
    struct Playback {
        unsigned firstMesh = ~0u, track = ~0u, started = 0;
        float seconds = 0, sampled = -1;
        std::vector<Vertex> vertices;
    };
    std::vector<Playback> playback;
    void initMotions();
    unsigned motionSlot(MotionActor actor) const;
    const std::vector<unsigned> &motionParts(unsigned slot) const;
    unsigned motionIndex(unsigned slot, Motion action, std::string_view name, unsigned row = ~0u) const;
    bool startMotion(unsigned slot, unsigned track, float seconds);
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
    void updatePartyPose(const Cycle &leader, const Cycle &member, bool playerMoved, bool memberMoved);
#ifdef DAO_AREA_INTERPOLATED_POSES
    void renderPartyPose(float fraction, bool leaderVisible, bool memberVisible);
    Cycle previousLeader, previousMember, displayedLeader, displayedMember;
#endif
    void animate(const Cycle &cycle, bool guest);
    void samplePalette(const Cycle &cycle, unsigned first, unsigned end);
    void poseParts(const Cycle &cycle, const std::vector<unsigned> &parts,
                   unsigned first, unsigned end, bool local);
    struct Visitor {
        std::vector<unsigned> parts;
        gfx::Matrix model{};
        GroundContact ground{};
        collision::BodyId body = collision::noBody;
        bool prone = false, active = false;
        bool supported() const { return prone || body!=collision::noBody; }
        unsigned sampled = 0;
        std::uint32_t roomMask = 0;
    };
    using ResidentPlan = std::array<bool,ScenePopulation::capacity>;
    bool planResidents(const ResidentChange *changes, std::size_t count, ResidentPlan &target,
                       unsigned *refused, bool checkFollower = true) const;
    void applyResidents(const ResidentPlan &target, bool animate);
    struct PlaceableState {
        unsigned state = 0;
        bool active = false;
    };
    struct Placeable {
        collision::BodyId body = collision::noBody;
        PlaceableState current;
        unsigned from = 0, started = 0;
        gfx::Matrix root{};
    };
    using PlaceablePlan = std::vector<PlaceableState>;
    unsigned placeableIndex(unsigned record) const;
    void installPlaceables(const world::Area *placements);
    bool planPlaceables(const PlaceableChanges &, PlaceablePlan &, const ResidentPlan &,
                        unsigned *refusedResident, unsigned *refusedRecord, bool staging = false) const;
    void applyPlaceables(const PlaceablePlan &, bool animate);
    bool blocks(unsigned index, PlaceableState state) const;
    gfx::Matrix placeableModel(unsigned index, unsigned instance, float fraction) const;
    std::vector<Placeable> placed;
    void populate(const world::Area *placements);
    void sampleResident(unsigned i);
    void updateCamera(bool findClearView = false);
    void inspect();
    struct View {
        Vec3 feet, companionFeet, eye, ahead;
        float yaw, pitch, facing, companionFacing;
        GroundContact leaderGround, companionGround;
        std::uint32_t rooms;
        bool firstPerson;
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
    std::vector<unsigned> playerParts, memberParts;
    Follower ally;
    unsigned actorLimit;
    std::vector<Visitor> visitors;
    unsigned drawSlots = 0;
    unsigned ticks = 0, lastIdleUpdate = 0;
    Cycle leaderCycle, memberCycle;
    std::vector<Visible> opaque, alpha;
    SceneStats counts;
    Vec3 eye{}, ahead{};
    float yaw = 0, facing = 0, pitch = 0, distance = 0;
    bool firstPerson = false;
    std::uint32_t visibleRooms = ~0u;
    Vec3 lastRoomCheck{};
    GroundContact leaderGround{}, companionGround{};
    std::uint64_t lastPhysics = 0;
    unsigned messageTime = 0;
    char notice[80]{};
};
} // namespace dao::vita
