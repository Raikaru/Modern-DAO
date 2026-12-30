#include "preset.h"
#include "animation_clip.h"
#include "area_actors.h"
#include "gff3.h"
#include "world.h"
#include "scene/internal.h"
#include "../area/avatar.h"
#include "../area/actor_bindings.h"
#include "../area/template_actor.h"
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
    std::map<std::string,std::pair<HeadPreset,int>> presets;
    const bool all = keys.empty();
    for (const auto &head : config.heads) {
        for (int id : {1,3}) {
            const auto key = motions.alternateWeapons ? armedAvatarResource(id,head.resource) :
                                                       avatarResource(id,head.resource);
            require(world::resourceName(key) && presets.emplace(key,std::make_pair(head,id)).second,
                    "Invalid avatar resource");
            if (all) keys.push_back(key);
            if (!motions.alternateWeapons) break;
        }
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
        const auto &[head,classId] = presets.at(key);
        dalishCharacter(pack,game,head,config.tattoo,lod,maxSize,classId);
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
void actorPreviews(const data::Installation &game, const fs::path &directory,
                   const std::string &resource, const std::vector<Word> &records,
                   MotionRequest motions, Word lod, Word maxSize, bool local)
{
    ImportCounts counts;
    const auto area = importArea(game,resource,counts);
    const auto bytes = game.read(resource+".are");
    const Gff3 source(bytes,"ARE V3.2");
    const auto frames = 1+Word(std::lround(animation::Clip(game.read("mov.walkf.ani")).duration*30));
    const auto scenes = directory/"scenes", areas = directory/"areas";
    fs::create_directories(scenes);
    fs::create_directories(areas);
    const auto floor = previewFloor();
    motions.combat = true;
    resolveMotionRows(game,motions);
    const auto clips = actorClips(motions,area);
    for (const auto *node : {"walkf","runf"})
        if (std::find(motions.names.begin(),motions.names.end(),node)==motions.names.end())
            motions.names.emplace_back(node);
    std::set<std::string> keys;
    for (const auto record : records) {
        const auto it = std::find_if(area.objects.begin(),area.objects.end(),[&](const auto &o) {
            return o.type==world::Type::creature && o.record==record;
        });
        require(it!=area.objects.end(),"Missing actor preview record");
        const auto tag = area.text(it->tag);
        const auto key = local ? placedActorResource(resource,record) : templateActorResource(tag);
        if (local) {
            const auto index = unsigned(it-area.objects.begin());
            require(bool(placedEncounter(area,index,scenes.string(),resource)),
                    "Actor needs an unambiguous placement and short area name");
        } else require(!key.empty() && area.unique(world::Type::creature,tag)==&*it,
                       "Actor preview needs a unique, short creature tag");
        require(keys.insert(key).second,"Duplicate actor preview");
        const bool prone = local && startsProne(area,*it);
        Pack pack;
        pack.compressed = true;
        pack.motionRequest = placedMotions(motions,prone,simulatesDeath(area,*it));
        if (auto target = clips.find(std::string(area.text(it->resource))); target!=clips.end())
            target->second.apply(pack.motionRequest);
        const auto duration = templateCharacter(pack,game,source,it->record,std::string(area.text(it->resource)),
                                                lod,maxSize,frames,prone);
        require(duration>0 && !pack.placeables.motions.empty(),"Missing actor preview motion");
        pack.write(scenes/key,{floor.data(),floor.size()});
        previewArea(areas,key);
        std::printf("actor_preview=%s record=%u vertices=%u bones=%u frames=%u motions=%zu\n",
                    key.c_str(),record,pack.header.vertices,pack.header.bones,pack.header.frames,
                    pack.placeables.motions.tracks.size());
    }
}
} // namespace dao::vita::convert
