#pragma once

#include "scene/scene.h"
#include <functional>
#include <map>
#include <utility>

namespace dao::vita::convert {
// Keep pass selection on the conversion host. A Vita only needs the
// existing twoSided flag and the signed geometric winding.
class MaterialCulling {
public:
    using Read = std::function<data::Bytes(const std::string &)>;
    explicit MaterialCulling(Read source) : read(std::move(source)) {}
    gfx::Cull front(std::string library, std::string semantic);

private:
    Read read;
    using Passes = std::map<std::string,std::vector<std::string>>;
    std::map<std::string,Passes> libraries;
    std::map<std::string,gfx::Cull> states;
};

scene::Scene loadWithMaterialCulling(const data::Installation &game, const std::string &layout);
} // namespace dao::vita::convert
