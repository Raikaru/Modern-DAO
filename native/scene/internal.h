#pragma once

#include "scene.h"

#include <Gff4/FieldIds.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include <utility>

namespace dao::scene {
using namespace Gff4::FieldId;
using data::Gff;
using data::Word;
using glm::vec2;
using glm::vec3;
using glm::vec4;
using glm::mat4;

inline void require(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

inline bool finite(vec3 v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline mat4 placement(vec3 pos, glm::quat q, float scale = 1)
{
    const auto length = glm::dot(q, q);
    require(finite(pos) && length > 0.5f && length < 1.5f && scale > 0 && scale < 10000,
            "Invalid model placement");
    return glm::scale(glm::translate(mat4(1), pos) * glm::mat4_cast(glm::normalize(q)), vec3(scale));
}

inline mat4 placement(Gff::Record data, Word scale = 0)
{
    return placement(data.get<vec3>(Position), data.get<glm::quat>(Orientation), scale ? data.get<float>(scale) : 1);
}

struct Part {
    mat4 local{1};
    std::string id;
    gfx::Draw draw{};
    vec4 bounds{};
    float tiling = 0;
    bool uvLight = false;
    bool billboard = false;
    float nearDistance = 0, farDistance = 400;
};

struct Surface {
    Word diffuse = 0, maskA = 0, maskB = 0;
    float repeats = 0;
    bool alpha = false;
    gfx::Cull materialFront = gfx::Cull::none;
};

using Model = std::vector<Part>;

class Builder {
    using ResolveFront = std::function<gfx::Cull(const std::string &, const std::string &)>;
    const data::Installation &game;
    bool allowBC;
    ResolveFront resolveFront;
    std::set<Word> unconfirmed;
    Scene result;
    std::map<std::string, Word> textures;
    std::map<std::string, Model> models;
    std::map<std::string, Surface> materials;
    std::vector<std::string> plants;
    size_t textureBytes = 0;

    Word texture(std::string name, bool alpha, Word maxSize = 2048);
    Surface material(std::string name);
    Part chunk(Gff::Record mesh, Gff::Record block, const Surface &surface);
    void visit(Gff::Record node, Gff::Record mesh, const mat4 &parent, Model &parts, unsigned depth, size_t &budget);
    Model model(const std::string &name);
    Model tree(const std::string &name);
    void room(const std::string &name);
    void place(const Part &part, mat4 world, vec3 color, Word light = 0);
    void commit(Part &part);
    Word vertex(vec3 p, vec2 uv, vec3 normal, vec2 light = {});
    void triangle(Word a, Word b, Word c);
public:
    Builder(const data::Installation &game, bool bc, ResolveFront resolve = {})
        : game(game), allowBC(bc), resolveFront(std::move(resolve)) {}
    Scene build(const std::string &layout);
    // Placeable models are referenced by campaign tables outside an ARL.
    // Isolate their texture indices and keep the room builder untouched.
    static std::pair<Model,gfx::Geometry> readModel(const data::Installation &game,
                                                    const std::string &name)
    {
        Builder reader(game,false);
        reader.result.geometry.textures.push_back({1,1,{255,255,255,255}});
        auto parts = reader.model(name);
        return {std::move(parts),std::move(reader.result.geometry)};
    }
};
} // namespace dao::scene
