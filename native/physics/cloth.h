#pragma once

#include "area.h"

#include <optional>

namespace Physics {
struct MeshFootprint;
}

namespace dao::collision {

// DAO disables rigid and self contacts when creating a cloth. Shapes take
// part in the attachment pass, then supply world-space targets each step.
struct ClothSettings {
    float density = 1, stretch = 1, bend = 0, damping = 0;
    unsigned iterations = 5;
    bool gravity = true, frozen = false;
    Vec3 acceleration{};
    float wakeTime = 0.4f, sleepSpeed = 0.01f;
};

struct ClothSource {
    unsigned numVertices, numTriangles;
    const void *points, *indices;
    unsigned pointStride, indexWidth;
    float weldingDistance;
};

struct ClothBounds {
    Vec3 center;
    float radius;
};

class Cloth {
public:
    // Decode an unweighted little-endian PC v3 record or a geometry-only
    // stream produced by cook(). Input storage can be released immediately.
    static std::optional<Cloth> create(const void *bytes, size_t size,
                                       const Pose &pose = {}, const ClothSettings &settings = {});
    static std::vector<unsigned char> cook(const ClothSource &mesh);

    // An explicit pin and an overlapping vertex both follow a position in
    // shape space. The caller owns the body handles and their lifetimes.
    static std::optional<Vec3> overlap(const Shape &shape, const Pose &worldPose,
                                       Vec3 point, float thickness);
    static Vec3 transform(const Pose &pose, Vec3 local);
    static Vec3 toLocal(const Pose &pose, Vec3 point);
    bool pin(size_t vertex, Vec3 target);
    void release(size_t vertex);
    Vec3 reactionImpulse(size_t vertex) const;

    void setAcceleration(Vec3 value);
    void setFrozen(bool value);
    void sleep();
    void wake(float seconds);
    bool frozen() const { return settings.frozen; }
    bool sleeping() const { return asleep; }
    bool step(float seconds, Vec3 gravity);

    const std::vector<Vec3> &positions() const { return points; }
    const std::vector<Vec3> &normals() const { return surfaceNormals; }
    const std::vector<unsigned> &indices() const { return triangles; }
    ClothBounds bounds() const;
    bool write(Physics::MeshFootprint &output) const;
    size_t memoryBytes() const;

private:
    Cloth() = default;
    struct Particle {
        float inverseMass = 0;
        Vec3 velocity{}, previous{}, target{}, impulse{};
        bool pinned = false;
    };
    struct Link {
        unsigned a, b;
        float length, multiplier;
    };
    ClothSettings settings;
    std::vector<Vec3> points, surfaceNormals;
    std::vector<Particle> particles;
    std::vector<unsigned> triangles;
    std::vector<Link> stretch, bend;
    bool asleep = false;
    float awakeTime = 0;

    void makeLinks();
    void updateNormals();
    void solve(std::vector<Link> &links, float compliance, float inverseStep);
    void advance(float dt, Vec3 acceleration, float pinFraction);
};
} // namespace dao::collision
