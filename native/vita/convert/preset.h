#pragma once
#include "character.h"

namespace dao::vita::convert {
struct HeadPreset {
    Word gender;
    std::string resource;
};
struct DalishPresets {
    std::string tattoo;
    std::vector<HeadPreset> heads;
};
DalishPresets dalishPresets(data::Bytes xml);
bool applyTarget(std::vector<glm::vec3> &out, const std::vector<glm::vec3> &base,
                 const std::vector<glm::vec3> &target, float weight);
void applyPreset(const data::Installation &game, data::Gff::Record row, Outfit &outfit,
                 const Tint &ink);
void dalishCharacter(Pack &pack, const data::Installation &game, const HeadPreset &preset,
                     const std::string &tattoo, Word lod, Word maxSize, int classId);
void dalishAvatars(const data::Installation &game, const data::fs::path &directory,
                   std::vector<std::string> keys, MotionRequest motions, Word lod, Word maxSize);
void actorPreviews(const data::Installation &game, const data::fs::path &directory,
                   const std::string &area, const std::vector<Word> &records,
                   MotionRequest motions, Word lod, Word maxSize, bool local);
} // namespace dao::vita::convert
