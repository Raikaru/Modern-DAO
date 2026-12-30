#pragma once

// Little-endian .dav. All arrays are tightly packed after Header in the
// order of their counts. The last section holds the texture bytes.
// Keep the original collision envelope in a separate, matching .bin.
#include <cstdint>

namespace dao::vita {
// Appearance dimensions precede the controller's radius scaling. The
// original apr_base entries reach 6.5 metres tall and 3 metres in radius.
constexpr bool validActorDimensions(float height, float radius)
{
    return height>0 && height<=6.5f && radius>0 && radius<=3;
}

constexpr std::uint32_t areaVersion = 2;
constexpr std::uint32_t partyAreaVersion = 3;
constexpr std::uint32_t crowdAreaVersion = 4;
constexpr std::uint32_t populatedPartyVersion = 5;
constexpr std::uint32_t rosterAreaVersion = 6;
constexpr std::uint32_t populatedRosterVersion = 7;
constexpr bool hasRoster(std::uint32_t version) {
    return version == rosterAreaVersion || version == populatedRosterVersion;
}
constexpr bool hasPartyMember(std::uint32_t version) {
    return version == partyAreaVersion || version == populatedPartyVersion || hasRoster(version);
}
constexpr bool hasPopulation(std::uint32_t version) {
    return version == crowdAreaVersion || version == populatedPartyVersion || version == populatedRosterVersion;
}
constexpr bool supportedAreaVersion(std::uint32_t v) {
    return v == areaVersion || hasPartyMember(v) || hasPopulation(v);
}
constexpr std::uint32_t noSkin = 0xffffffffu;
enum MeshFlag : std::uint32_t {
    cutout = 1, player = 2, billboard = 4, unlit = 8, twoSided = 16,
    placeable = 32, // Rigid instance ranges require the matching DPL1 table.
    sharedResident = 64, // First mesh of a resident with extra DPL1 placements.
    navigationGrid = 128, // First resident mesh when DPL1 includes NAV1.
    motionSet = 256, // First mesh of a rig with extra MOT1 animation tracks.
    bodyLod2 = 512, bodyLod3 = 1024, // Converted body level, independent of the face.
    primaryWeapon = 2048, alternateWeapon = 4096 // Optional paired weapon sets on a skinned rig.
};
constexpr unsigned weaponMeshes = primaryWeapon | alternateWeapon;
enum TextureFormat : std::uint32_t { rgba8 = 0, bc1 = 1, bc3 = 3 };

struct Header {
    char magic[8] = {'D','A','O','V','I','T','A',0};
    std::uint32_t version = areaVersion;
    std::uint32_t meshes = 0, instances = 0, textures = 0, vertices = 0, indices = 0;
    std::uint32_t skins = 0, bones = 0, frames = 0, textureBytes = 0;
    float spawn[3] = {}, yaw = 0; // feet, radians. Zero faces +Y, positive toward +X.
    float height = 1.8f, radius = .35f, fps = 24;
    float sky[3] = {.53f,.63f,.72f}, sun[3] = {-.48f,-.36f,.8f};
    float ambient[3] = {.46f,.49f,.53f}, direct[3] = {.71f,.63f,.50f};
    std::uint32_t collisionBytes = 0, collisionCrc32 = 0; // standard zlib CRC-32
    std::uint32_t rooms = 0; // Room array immediately after palettes, before texels
};

struct Mesh {
    std::uint32_t firstVertex, vertexCount, firstIndex, indexCount;
    std::uint32_t texture, flags, firstSkin = noSkin;
};

struct Instance {
    std::uint32_t mesh;
    float model[16]; // column-major, local to world or to the player's frame
    float center[3], radius; // sphere in world space, local to the player for player meshes
    float nearDistance = 0, farDistance = 400;
    std::uint32_t tint = 0xffffffffu; // R in low byte
    std::uint32_t roomMask = 0; // Zero for outdoor, global or unresolved objects
};

struct Room {
    std::int32_t id; // Authored collision room ID at the player's feet
    std::uint32_t visibleMask; // Includes the current room
};

// DAV v3 and v5. One descriptor follows the room table, before texels.
// Guest meshes and palette slots form contiguous suffixes of the tables.
// All poses use the same sample count and rate, with separate playheads.
struct PartyMember {
    std::uint32_t firstMesh = 0, firstBone = 0;
    float spawn[3] = {}, yaw = 0, height = 0, radius = 0;
};
static_assert(sizeof(PartyMember) == 32);

// DAV v4 stores a fixed-size roster after rooms. DAV v5 writes it after
// the v3 follower descriptor. Each resident occupies a suffix up to the
// next resident or the end of both tables. Resident skin indices are
// local. The moving party shares the palette before the first resident.
// Pose zero is the resting pose. Frames [1,frames) loop over 'seconds'.
struct Resident {
    PartyMember actor;
    float seconds = 0;
};
template<unsigned Slots> struct ResidentRoster {
    static constexpr unsigned capacity = Slots;
    std::uint32_t count = 0;
    Resident residents[capacity]{};
};
using Population = ResidentRoster<12>; // DAV v4/v5 descriptor on disk
using ScenePopulation = ResidentRoster<64>; // includes shared placements at runtime
static_assert(sizeof(Population) == 436);

struct Texture {
    std::uint32_t width, height, format, levels, offset, bytes;
    // Level 0 first, tight rows or BC blocks, little-endian RGBA or DDS order.
    // Offset is relative to the texture bytes section.
};

struct Vertex {
    float x, y, z;
    std::uint32_t rgba;
    std::uint16_t u, v; // IEEE binary16
    std::int8_t nx, ny, nz, nw; // signed normalized
};
// Each index is relative to Mesh::firstVertex. If the count is odd, a
// zero uint16 padding word follows the entire index array.
struct Skin {
    std::uint8_t bone[4], weight[4]; // weights sum to 255
};
// frames * bones, frame-major. Final skin matrices include inverse bind.
// Frame 0 is the resting pose. Frames 1..N-1 are a looping walk clip.
struct Palette {
    float m[12]; // three rows of four, applied to column positions
};

static_assert(sizeof(Header) == 136 && sizeof(Mesh) == 28 && sizeof(Instance) == 100 && sizeof(Room) == 8);
static_assert(sizeof(Texture) == 24 && sizeof(Vertex) == 24 && sizeof(Skin) == 8 && sizeof(Palette) == 48);
} // namespace dao::vita
