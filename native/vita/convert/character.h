#pragma once

#include "pack.h"
#include <array>
#include <stdexcept>
#include <string_view>
#include <glm/gtc/quaternion.hpp>

namespace dao::vita::convert {
struct Gff3;
// Diffuse channels and their opacities as stored in the material tint file.
// The fourth channel colors exposed skin on armor and facial materials.
struct Tint {
    glm::vec4 opacity{};
    glm::vec3 rgb[4] = {glm::vec3(1),glm::vec3(1),glm::vec3(1),glm::vec3(1)};
};

using Textures = std::map<std::string,std::string>;
struct MorphNode {
    std::vector<glm::vec3> positions;
    Textures textures;
    std::map<std::string,std::vector<glm::vec4>> parameters;
};

struct Part {
    std::string model, socket;
    float displacement = 0;
    Tint tint;
    bool head = false, lashes = false;
    std::string drawnSocket;
    float drawnDisplacement = 0;
    Word weaponFlags = 0;
};

struct Outfit {
    std::vector<Part> parts;
    std::map<std::string,MorphNode> morph;
    Word appearance = data::nullRef, gender = 0;
    std::string weaponTree;
    Word bodyLod = 0;
    std::string alternateWeaponTree;
};

struct MotionSource {
    Motion action;
    std::string node, file;
    bool drawn;
    WeaponTrack weapon = WeaponTrack::common;
    Word partner = data::nullRef;
};
// IDs in anim_base/anim_combat. Creature finishers have separate weapon
// reactions and looping poses. The effect handler can also request get-up.
inline bool pairedAnimation(Word row)
{
    return row==263 || (row>=268 && row<=270) || (row>=278 && row<=283) ||
           (row>=336 && row<=345) || (row>=364 && row<=366) ||
           row==2019 || (row>=2053 && row<=2057);
}
// Returns false for an authored cue beyond the end of the selected ANI.
bool appendMotionEvent(dpl::Motions &out, dpl::MotionTrack &track, MotionEvent cue,
                       std::string_view text);
void resolveMotionRows(const data::Installation &game, MotionRequest &request);
std::vector<MotionSource> motionSources(const data::Installation &game, const Outfit &outfit,
                                        const MotionRequest &request);

// Mirrors ObjectNodeMesh::UpdateBonePalette. Exported detail levels can
// omit named joints while retaining their indices in the local bone list.
inline Word paletteBone(Word requested, Word first, Word total, const std::map<Word,Word> &nodes)
{
    const Word index = requested < total ? requested : 0;
    if (index < total && nodes.count(index)) return index;
    if (first < total && nodes.count(first)) return first;
    throw std::runtime_error("Missing bone and palette root");
}

gfx::Image characterTexture(const data::Installation &game, const Textures &maps, const Part &part,
                            const MorphNode &node, Word maxSize);
void skinCharacter(Pack &pack, const data::Installation &game, const Outfit &outfit, Word maxSize);
void skinAvatar(Pack &pack, const data::Installation &game, const Outfit &outfit, Word maxSize,
                const std::string &rest, const std::string &walk);
void savedCharacter(Pack &pack, const data::Installation &game, const data::fs::path &save,
                    Word lod, Word maxSize, PartyIdentity *identity = nullptr);
glm::quat decodeRotation(std::uint64_t packed, unsigned width);
glm::quat decodeRotation48(const std::array<std::uint16_t,3> &words);
float skinIdle(Pack &pack, const data::Installation &game, const Outfit &outfit, Word maxSize,
               const std::string &animation, Word totalFrames);
void residents(Pack &pack, const data::Installation &game, const data::fs::path &save,
               const data::Party &party, Word count, Word lod, Word maxSize, bool optional = false);
std::string companion(Pack &pack, const data::Installation &game, const data::fs::path &save,
                      const data::Party &party, Word lod, Word maxSize, Word partySlot = 1,
                      PartyIdentity *identity = nullptr);
float templateCharacter(Pack &pack, const data::Installation &game, const Gff3 &area,
                        Word record, const std::string &name, Word lod, Word maxSize,
                        Word totalFrames, bool prone);
} // namespace dao::vita::convert
