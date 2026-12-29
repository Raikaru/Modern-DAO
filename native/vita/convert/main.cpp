#include "pack.h"
#include "../area/collision_pack.h"

#include <Gff4/FieldIds.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace dao::vita::convert {
namespace fs = data::fs;
namespace {
using data::View;
using namespace Gff4::FieldId;

void require(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

struct AreaName {
    const char *name, *resource, *arrival;
};
struct Options {
    bool character = true, compressed = false, simplify = false, packedCollision = false;
    Word maxTexture = 0, playerLod = 0;
};
constexpr AreaName areas[] = {
    {"forest", "bed100ar_forest_clearing", "bed100wp_start"},
    {"ruins", "bed110ar_elven_ruins", "bed110wp_from_forest"},
    {"denerim", "den200ar_market", "den200wp_market_center"}
};

// ARE stores placement records in the GFF3 WaypointList. Read each
// requested waypoint by its campaign tag so a save is optional.
data::Character arrival(const Bytes &bytes, std::string_view target)
{
    const View file{bytes.data(),bytes.size()};
    const auto section = [&](size_t offset, size_t stride) {
        return file.sub(file.word(offset), stride*file.word(offset+4));
    };
    const auto records = section(8,12), fields = section(16,12), labels = section(24,16);
    const auto values = section(32,1), indices = section(40,1), lists = section(48,1);
    auto record = [&](Word index) {
        std::map<std::string, View> result;
        const auto row = records.sub(size_t(index)*12,12);
        const size_t first = row.word(4), count = row.word(8);
        require(count <= fields.size/12, "Invalid ARE record");
        for (size_t i = 0; i < count; ++i) {
            const size_t id = count == 1 ? first : indices.word(first+i*4);
            const auto f = fields.sub(id*12,12);
            const auto label = labels.ascii(size_t(f.word(4))*16,16);
            result.emplace(label.substr(0,label.find('\0')), f);
        }
        return result;
    };
    const auto waypoints = record(0).at("WaypointList");
    require(waypoints.word(0)==15, "Expected ARE waypoint list");
    const size_t start = waypoints.word(8), n = lists.word(start);
    const auto rows = lists.sub(start+4,n*4);
    for (size_t i = 0; i < n; ++i) {
        const auto fields = record(rows.word(4*i));
        auto it = fields.find("Tag");
        if (it == fields.end() || it->second.word(0)!=10) continue;
        const size_t offset = it->second.word(8);
        if (data::lower(values.ascii(offset+4,values.word(offset))) != target) continue;
        const auto read = [&](const char *key) {
            const auto f = fields.at(key);
            require(f.word(0)==8 && std::isfinite(f.get<float>(8)), "Invalid waypoint coordinate");
            return f.get<float>(8);
        };
        return {0, {read("XPosition"),read("YPosition"),read("ZPosition")},1.6f,.35f,
                2*std::atan2(read("ZOrientation"), read("WOrientation"))};
    }
    throw std::runtime_error("Missing campaign arrival waypoint");
}

void convert(const data::Installation &game, AreaName area, const fs::path &folder,
             const fs::path &save, const Options &options)
{
    const auto are = game.read(std::string(area.resource)+".are");
    const auto layout = data::areaLayout(are);
    data::Character start{};
    if (save.empty()) start = arrival(are,area.arrival);
    else {
        const auto party = data::readParty(game,save);
        require(party.layout == layout, "Saved party belongs to a different area");
        start = party.characters.at(party.selected);
    }
    data::Gff map(game.read(layout+".arl"),"ARL ");
    const auto physics = map.root().child(EnvAreaPathfindExport).child(AreaGridArea)
                            .child(EnvStatPhys).blob(EnvStatPhysData);
    const auto bodies = collision::Area::decode(physics.p,physics.size);
    require(!bodies.actors.empty(), "Missing area collision");
    const auto scene = scene::load(game,layout,false);
    Pack pack;
    pack.compressed = options.compressed;
    auto &h = pack.header;
    h.spawn[0] = start.feet.x;
    h.spawn[1] = start.feet.y;
    h.spawn[2] = start.feet.z;
    h.yaw = -start.yaw;
    h.height = start.height;
    h.radius = start.radius;
    std::copy_n(scene.lighting.fog.begin(),3,h.sky);
    std::copy_n(scene.lighting.sun.begin(),3,h.sun);
    std::copy_n(scene.lighting.ambient.begin(),3,h.ambient);
    std::copy_n(scene.lighting.direct.begin(),3,h.direct);
    const auto count = scene.geometry.vertices.size();
    const Word limit = options.maxTexture ? options.maxTexture :
                       count > 200000 ? 128 : scene.geometry.textures.size() < 40 ? 512 : 256;
    pack.visibility(game,layout,map.root());
    require(pack.roomMasks.empty() || pack.roomMasks.size()==scene.rooms+1,"Room mapping mismatch");
    pack.scenery(scene,limit);
    if (options.simplify) pack.simplify();
    if (options.character) pack.character(game,options.playerLod,options.maxTexture ? options.maxTexture : 256);
    if (options.packedCollision) {
        const auto bytes = packCollision(bodies);
        pack.write(folder/area.name,{bytes.data(),bytes.size()});
    } else {
        pack.write(folder/area.name,physics);
    }
    std::printf("%s %s rooms=%u models=%u trees=%u skipped=%u actors=%zu meshes=%u instances=%u "
                "vertices=%u triangles=%u textures=%u pixels=%u bones=%u frames=%u bytes=%llu\n",
                area.name,layout.c_str(),scene.rooms,scene.models,scene.trees,scene.skipped,bodies.actors.size(),
                h.meshes,h.instances,h.vertices,h.indices/3,h.textures,h.textureBytes,h.bones,h.frames,
                static_cast<unsigned long long>(fs::file_size(folder/(std::string(area.name)+".dav"))));
    std::fflush(stdout);
}
} // namespace

int run(int argc, char **argv)
{
    fs::path gamePath, folder, save;
    std::string selected = "all";
    Options options;
    constexpr auto usage = "dao_vita_convert --game INSTALL --out FOLDER [--area forest|ruins|denerim "
                           "[--save FILE]] [--static] [--bc] [--max-texture 64..2048] "
                           "[--player-lod 0|2|3] [--simplify] [--packed-collision]";
    for (int i = 1; i < argc; ++i) {
        const std::string key = argv[i];
        if (key == "--help") { std::puts(usage); return 0; }
        if (key == "--static") { options.character = false; continue; }
        if (key == "--bc") { options.compressed = true; continue; }
        if (key == "--simplify") { options.simplify = true; continue; }
        if (key == "--packed-collision") { options.packedCollision = true; continue; }
        if (i+1 == argc) throw std::invalid_argument("Option requires a value");
        const char *value = argv[++i];
        if (key == "--game") gamePath = value;
        else if (key == "--out") folder = value;
        else if (key == "--area") selected = value;
        else if (key == "--save") save = value;
        else if (key == "--max-texture" || key == "--player-lod") {
            Word number;
            const auto end = value + std::strlen(value);
            const auto parsed = std::from_chars(value,end,number);
            require(parsed.ec==std::errc{} && parsed.ptr==end,"Expected an unsigned integer");
            if (key=="--player-lod") {
                require(number==0 || number==2 || number==3,"Expected player LOD 0, 2 or 3");
                options.playerLod = number;
            } else {
                require(number>=64 && number<=2048 && !(number&(number-1)),
                        "Expected a power-of-two texture limit between 64 and 2048");
                options.maxTexture = number;
            }
        }
        else throw std::invalid_argument("Unknown option "+key);
    }
    if (gamePath.empty() || folder.empty() || (!save.empty() && selected=="all"))
        throw std::invalid_argument(usage);
    fs::create_directories(folder);
    data::Installation game(gamePath);
    bool found = false;
    for (const auto &area : areas) if (selected=="all" || selected==area.name) {
        convert(game,area,folder,save,options);
        found = true;
    }
    require(found, "Unknown area");
    return 0;
}
} // namespace dao::vita::convert

int main(int argc, char **argv)
{
    try { return dao::vita::convert::run(argc,argv); }
    catch (const std::exception &e) { std::fprintf(stderr,"Conversion failed. %s\n",e.what()); return 1; }
}
