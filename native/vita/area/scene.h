#pragma once
#include "assets.h"
#include "follower.h"
#include <array>
#include <memory>

namespace dao::vita {
struct Input {
    float right = 0, forward = 0, lookX = 0, lookY = 0, zoom = 0;
    bool inspect = false, reset = false, order = false;
};

struct SceneStats {
    unsigned visible = 0, culled = 0, cells = 0, visited = 0;
    unsigned playerDraws = 0, triangles = 0;
    unsigned companionDraws = 0, companionMoves = 0, companionBlocked = 0;
    float companionTravelled = 0;
    unsigned moves = 0, blocked = 0;
    float travelled = 0;
};

class Scene {
public:
    Scene(AssetPack pack, Renderer &renderer);
    void reset();
    void tick(Input input, Physics::Clock clock = nullptr);
    void prepare(Frame &frame, unsigned width, unsigned height);
    const Physics &physics() const { return *world; }
    const AssetPack &pack() const { return assets; }
    const SceneStats &stats() const { return counts; }
    bool hasCompanion() const { return assets.hasCompanion(); }
    const Follower &companion() const { return ally; }
    const char *message() const { return messageTime > 0 ? notice : ""; }
    Vec3 camera() const { return eye; }
    float heading() const { return yaw; }
    std::uint64_t physicsUs() const { return lastPhysics; }

private:
    struct Cell {
        Vec3 center{};
        float radius = 0;
        std::vector<unsigned> objects;
    };
    struct Animated {
        std::vector<Vertex> bind, result;
    };
    struct Visible {
        unsigned index, mesh;
        float distance2;
    };
    void partition();
    struct Cycle {
        float walk = 0, blend = 0;
        bool advance(float stride, const Header &h);
    };
    void animate(const Cycle &cycle, bool guest);
    void updateCamera(bool findClearView = false);
    void inspect();
    AssetPack assets;
    std::unique_ptr<Physics> world;
    std::vector<Cell> cells;
    std::vector<Animated> avatar;
    std::vector<Palette> pose;
    std::vector<unsigned> playerParts, memberParts;
    Follower ally;
    Cycle leaderCycle, memberCycle;
    std::vector<Visible> opaque, alpha;
    SceneStats counts;
    Vec3 eye{}, ahead{};
    float yaw = 0, facing = 0, pitch = 0, distance = 0;
    bool firstPerson = false;
    std::uint32_t visibleRooms = ~0u;
    Vec3 lastRoomCheck{};
    std::uint64_t lastPhysics = 0;
    unsigned messageTime = 0;
    char notice[80]{};
};
} // namespace dao::vita
