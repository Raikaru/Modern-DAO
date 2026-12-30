#pragma once
#include "format.h"
#include "motion.h"
#include "navigation.h"
#include <string>
#include <vector>

namespace dao::vita::dpl {
// DPL1 augments one DAV instance table. All fields are little endian.
// Fixed-width arrays follow the header in the same order as their counts.
// Objects own disjoint instance ranges. Placements of the same model share
// state transitions, poses, local action points and collision geometry.
using Word = std::uint32_t;
constexpr Word byteLimit = 4u << 20;
struct Header {
    char magic[4] = {'D','P','L','1'};
    Word bytes, checksum, instanceChecksum;
    Word objects, models, tracks, samples, points, boxes;
};
struct Object {
    Word record, model, firstInstance, active, state;
    float feet[3], yaw, radius;
};
struct Model {
    Word appearance, parts, states, firstTrack;
    Word firstPoint, points, firstBox, boxes;
};
struct Track {
    // Indexed by firstTrack + source * states + destination. A diagonal
    // entry is the destination's resting pose and carries its BlockVis.
    // An empty off-diagonal entry switches to the new pose immediately.
    Word firstSample = 0, frames = 0, blocks = 0;
    float seconds = 0;
};
struct Transform {
    float translation[3], rotation[4], scale; // quaternion in XYZW order
};
struct Point { float x,y,z; };
struct Box {
    Transform local;
    float half[3];
    Word mask;
};
static_assert(sizeof(Header)==40 && sizeof(Object)==40 && sizeof(Model)==32 &&
              sizeof(Track)==16 && sizeof(Transform)==32 && sizeof(Point)==12 && sizeof(Box)==48);

// Optional typed section after the rigid tables. A placement references
// one of the DAV's existing skinned rigs, without another copy of its
// geometry or animation. Every instance still has its own live identity.
struct ActorTable {
    char magic[4] = {'A','C','T','1'};
    Word count, populationChecksum;
};
struct Actor {
    Word record, sourceRecord, rig, active;
    float feet[3], yaw;
};
static_assert(sizeof(ActorTable)==12 && sizeof(Actor)==32);
constexpr Word extraActors = ScenePopulation::capacity-Population::capacity;

struct Data {
    std::vector<Object> objects;
    std::vector<Model> models;
    std::vector<Track> tracks;
    std::vector<Transform> samples;
    std::vector<Point> points;
    std::vector<Box> boxes;
    std::vector<Actor> actors;
    NavigationGrid navigation;
    Motions motions;

    bool empty() const { return objects.empty() && actors.empty() && navigation.empty() && motions.empty(); }

    const Track &track(const Model &m, unsigned from, unsigned to) const
    {
        return tracks[m.firstTrack + from*m.states + to];
    }
    static Data read(const std::string &path, const std::vector<Mesh> &meshes,
                     const std::vector<Instance> &instances, const Population &population,
                     const std::vector<Palette> &palettes);
    static Data decode(const std::vector<std::uint8_t> &bytes, const std::vector<Mesh> &meshes,
                       const std::vector<Instance> &instances, const Population &population,
                       const std::vector<Palette> &palettes = {});
};
} // namespace dao::vita::dpl
