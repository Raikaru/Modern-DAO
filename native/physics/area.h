#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace dao::collision {

struct Vec3 {
    float x, y, z;
};

struct Pose {
    Vec3 right{1, 0, 0}, forward{0, 1, 0}, up{0, 0, 1}, position{};
};

struct Mesh {
    std::vector<Vec3> points;
    std::vector<std::int32_t> indices;
    bool flipNormals = false;
};

// Numeric values are also used in the PhysX control CSV.
enum class Kind : int { sphere = 1, box = 2, capsule = 3, convex = 5, mesh = 6 };

// The campaign chooses the higher-priority rule for each coefficient.
enum class CombineMode : std::uint8_t { average, minimum, multiply, maximum };

struct SurfaceMaterial {
    float friction = 0, restitution = 0;
    CombineMode frictionMode = CombineMode::average, restitutionMode = CombineMode::average;
    bool valid() const;
};

struct Shape {
    Kind kind = Kind::box;
    Pose local;
    Vec3 extents{};          // half dimensions for a box
    float radius = 0;
    float height = 0;        // capsule cylinder, local Y axis
    size_t mesh = 0;         // World::addHull for convex or World::addMesh for triangles
    std::uint32_t flags = 0;
    std::uint32_t group = 5;
    std::uint32_t mask = 0;
    std::uint32_t material = 0;
    float skin = -1;
    float volume = 0;
    bool emitter = false;
    bool hasUserData = true; // some campaign reports require a linked shape record
    // Named materials are copied at creation. A missing surface inherits
    // the body's defaults, including on shapes from a static collection.
    std::optional<SurfaceMaterial> surface;
};

struct Actor {
    Pose pose;
    std::int32_t objectId = -1, roomId = -1, soundMaterial = -1;
    std::vector<Shape> shapes;
    std::uint32_t actorGroup = 0, actorFlags = 0;
};

// Regular CPU data, with no pointers into the input file or physics SDK.
struct Area {
    std::vector<Mesh> meshes;
    std::vector<Actor> actors;

    static Area decode(const void *payload, size_t length);
    static Area load(const std::string &path);
};

} // namespace dao::collision
