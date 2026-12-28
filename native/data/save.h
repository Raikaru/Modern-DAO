#pragma once

#include "resources.h"
#include "physics/area.h"

namespace dao::data {

struct Character {
    Word id;
    collision::Vec3 feet;
    float height, radius, yaw;
};

// Only the information needed to place the local party. Loading a save here
// does not execute scripts, change quests, or write to the profile.
struct Party {
    std::string area, layout;
    std::vector<Character> characters;
    size_t selected = 0;
};

std::string areaLayout(const Bytes &are);
Party readParty(const Installation &game, const fs::path &save);
collision::Area readCollision(const Installation &game, const std::string &layout);

} // namespace dao::data
