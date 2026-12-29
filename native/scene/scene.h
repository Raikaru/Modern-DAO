#pragma once

#include "data/save.h"
#include "renderer.h"
#include <glm/glm.hpp>

namespace dao::scene {

struct Instance {
    glm::mat4 model{1};
    glm::vec3 center{};
    float radius = 0;
    gfx::Draw draw{};
    float nearDistance = 0;
    float farDistance = 400;
    bool billboard = false;
    std::uint32_t room = 0; // One-based index in the sorted room resource list. Zero is global.
};

struct Scene {
    gfx::Geometry geometry;
    std::vector<Instance> objects;
    gfx::Lighting lighting;
    float fogDensity = 0;
    unsigned rooms = 0, models = 0, trees = 0, skipped = 0;

    gfx::Frame view(glm::vec3 eye, glm::vec3 direction, float aspect) const;
};

Scene load(const data::Installation &game, const std::string &layout, bool allowBC);

} // namespace dao::scene
