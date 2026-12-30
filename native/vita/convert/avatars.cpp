#include "preset.h"
#include "scene/internal.h"
#include "../area/avatar.h"
#include "../area/collision_pack.h"
#include "../world/area.h"
#include <cstdio>
#include <fstream>
#include <map>
#include <set>

namespace dao::vita::convert {
namespace {
namespace fs = data::fs;
using scene::require;

// A real single-character scene can be previewed directly or loaded into
// another area. Its only collider is a flat platform at the feet origin.
Bytes previewFloor()
{
    collision::Area preview;
    auto &platform = preview.actors.emplace_back();
    platform.pose.position.z = -.25f;
    auto &floor = platform.shapes.emplace_back();
    floor.extents = {4,4,.25f};
    floor.mask = 0x20; // Static world collision.
    return packCollision(preview);
}

void previewArea(const fs::path &directory, const std::string &key)
{
    world::Area area;
    const auto text = [&](const std::string &value) {
        const auto start = Word(area.strings.size());
        area.strings.insert(area.strings.end(),value.begin(),value.end());
        area.strings.push_back(0);
        return start;
    };
    area.layout = text(key);
    auto &root = area.objects.emplace_back();
    root.resource = root.tag = area.layout;
    auto &entry = area.objects.emplace_back();
    entry.record = 1;
    entry.type = world::Type::waypoint;
    entry.tag = text("preview");
    const auto data = area.encode();
    const auto path = directory/(key+".daw");
    const auto temporary = path.string()+".part";
    std::ofstream file;
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file.open(temporary,std::ios::binary);
    file.write(reinterpret_cast<const char *>(data.data()),std::streamsize(data.size()));
    file.close();
    fs::rename(temporary,path);
}
} // namespace

void dalishAvatars(const data::Installation &game, const fs::path &directory,
                   std::vector<std::string> keys, MotionRequest motions, Word lod, Word maxSize)
{
    const auto config = dalishPresets(game.read("chargenmorphcfg.xml"));
    std::map<std::string,HeadPreset> presets;
    const bool all = keys.empty();
    for (const auto &head : config.heads) {
        const auto key = avatarResource(1,head.resource);
        require(world::resourceName(key) && presets.emplace(key,head).second,"Invalid avatar resource");
        if (all) keys.push_back(key);
    }
    std::set<std::string> seen;
    for (const auto &key : keys)
        require(presets.count(key) && seen.insert(key).second,"Unknown or duplicate Dalish avatar");
    motions.combat = true;
    resolveMotionRows(game,motions);
    const auto scenes = directory/"scenes", areas = directory/"areas";
    fs::create_directories(scenes);
    fs::create_directories(areas);
    const auto floor = previewFloor();
    for (const auto &key : keys) {
        Pack pack;
        pack.motionRequest = motions;
        pack.compressed = true;
        const auto &head = presets.at(key);
        dalishCharacter(pack,game,head,config.tattoo,lod,maxSize);
        require(!pack.placeables.motions.empty(),"Missing avatar animations");
        pack.write(scenes/key,{floor.data(),floor.size()});
        previewArea(areas,key);
        const auto &h = pack.header;
        const auto size = fs::file_size(scenes/(key+".dav"))+fs::file_size(scenes/(key+".bin"))+
                          fs::file_size(scenes/(key+".dpl"))+fs::file_size(areas/(key+".daw"));
        std::printf("avatar=%s gender=%u vertices=%u triangles=%u textures=%u bones=%u frames=%u "
                    "motions=%zu bytes=%llu\n",key.c_str(),head.gender,h.vertices,h.indices/3,h.textures,
                    h.bones,h.frames,pack.placeables.motions.tracks.size(),static_cast<unsigned long long>(size));
        std::fflush(stdout);
    }
}
} // namespace dao::vita::convert
