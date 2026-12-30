#pragma once

#include "vita/area/format.h"
#include "vita/area/party_roster.h"
#include "vita/area/placeables.h"
#include "scene/scene.h"
#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace dao::vita::convert {
using data::Bytes;
using data::Word;
constexpr Word maxMeshVertices = 64000;

struct MotionRequest {
    bool combat = false;
    std::vector<std::string> names;
    std::map<std::string,Word> animationRows;
    Word poseFps = 30;
    bool alternateWeapons = false;
    bool paired = false;
    Word pairedPoseFps = 30;
    std::set<Word> pairedActors;
    std::map<Word,std::string> syncTrees;
    std::map<Word,std::set<Word>> actorRows;
    bool empty() const { return !combat && !paired && names.empty(); }
};

struct Pack {
    Header header{};
    PartyMember member{};
    PartyRoster roster;
    Population population{};
    dpl::Data placeables;
    MotionRequest motionRequest;
    std::vector<Mesh> meshes;
    std::vector<Instance> instances;
    std::vector<Texture> textures;
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
    std::vector<Skin> skins;
    std::vector<Palette> palettes;
    std::vector<Room> rooms;
    std::vector<Word> roomMasks;
    Bytes pixels;
    bool compressed = false;

    // Texture data is always in host RGBA order until the last stage.
    Word texture(const gfx::Image &source, Word maxSize, bool alpha);
    void geometry(const gfx::Geometry &source, Word first, Word count, Word texture, Word flags,
                  std::vector<Word> &local, const std::vector<Skin> *weights = nullptr);
    void scenery(const scene::Scene &scene, Word maxSize);
    void simplify();
    void visibility(const data::Installation &game, const std::string &layout, data::Gff::Record area);
    void navigation(data::Gff::Record grid);
    void character(const data::Installation &game, Word lod, Word maxSize);
    void write(const data::fs::path &file, data::View collision);
};

Word color(glm::vec3 linear);
Vertex vertex(const gfx::Vertex &v);
gfx::Image terrain(const gfx::Geometry &geometry, const gfx::Draw &draw, Word size);
glm::vec3 lighting(const scene::Scene &scene, const scene::Instance &object);
bool cutoutTexture(const gfx::Image &image);
void encodeBlocks(const gfx::Image &image, bool alpha, Bytes &out);
} // namespace dao::vita::convert
