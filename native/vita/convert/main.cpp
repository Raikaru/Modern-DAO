#include "character.h"
#include "area_actors.h"
#include "placeables.h"
#include "gff3.h"
#include "material_culling.h"
#include "party.h"
#include "preset.h"
#include "../area/collision_pack.h"
#include "../world/area.h"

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
    bool withCompanion = false, waypointStart = false, optionalActors = false, savedPlayer = false;
    bool useAreaActors = false, inactiveActors = false, fullParty = false;
    bool placeables = false, materialCulling = false, avatarPlaceholder = false;
    MotionRequest motions;
    fs::path partySave;
    Word maxTexture = 0, playerLod = 0, residentCount = 0;
    Word actorInstances = 0, residentMotionFps = 0;
    Word residentLod = data::nullRef;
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
    const Gff3 file(bytes,"ARE V3.2");
    const auto waypoints = file.record().at("WaypointList");
    require(waypoints.word(0)==15, "Expected ARE waypoint list");
    const size_t start = waypoints.word(8), n = file.lists.word(start);
    const auto rows = file.lists.sub(start+4,n*4);
    data::Character result{};
    bool found = false;
    for (size_t i = 0; i < n; ++i) {
        const auto fields = file.record(rows.word(4*i));
        auto it = fields.find("Tag");
        if (it == fields.end() || it->second.word(0)!=10) continue;
        if (data::lower(file.text(it->second)) != target) continue;
        const auto read = [&](const char *key) {
            const auto f = fields.at(key);
            require(f.word(0)==8 && std::isfinite(f.get<float>(8)), "Invalid waypoint coordinate");
            return f.get<float>(8);
        };
        require(!found,"Ambiguous campaign waypoint");
        result = {0, {read("XPosition"),read("YPosition"),read("ZPosition")},1.6f,.35f,
                  2*std::atan2(read("ZOrientation"), read("WOrientation"))};
        found = true;
    }
    require(found,"Missing campaign arrival waypoint");
    return result;
}

std::vector<std::string> addCompanions(Pack &pack, const data::Installation &game, const fs::path &save,
                                       const data::Party &local, const Options &options)
{
    const auto &path = options.partySave.empty() ? save : options.partySave;
    if (path.empty()) {
        require(options.optionalActors,"A companion requires --party-save or --save");
        std::puts("companion=0 reason=no-party-save");
        return {};
    }
    // A supplied file must parse even with --allow-missing-actors.
    data::Party visiting;
    if (!options.partySave.empty()) visiting = data::readParty(game,path);
    const auto &party = options.partySave.empty() ? local : visiting;
    const Word limit = options.maxTexture ? std::min(options.maxTexture,256u) : 256;
    if (options.fullParty) {
        require(!party.characters.empty() && party.characters.size()<=PartyRoster::capacity &&
                party.characters.front().id==pack.roster.actors[0].id,"Unsupported or mismatched saved party");
    }
    std::vector<std::string> tags;
    const Word count = options.fullParty ? Word(party.characters.size()) : 2;
    for (Word slot=1; slot<count; ++slot) {
        Pack guest;
        guest.compressed = true;
        guest.motionRequest = pack.motionRequest;
        PartyIdentity identity;
        try {
            tags.push_back(companion(guest,game,path,party,options.playerLod,limit,slot,
                                     options.fullParty ? &identity : nullptr));
        } catch (const std::runtime_error &error) {
            if (options.fullParty || !options.optionalActors) throw;
            std::printf("companion=0 reason=%s\n",error.what());
            return {};
        } catch (const std::out_of_range &) {
            if (options.fullParty || !options.optionalActors) throw;
            std::puts("companion=0 reason=unsupported-equipment");
            return {};
        }
        if (options.waypointStart || save.empty() || !options.partySave.empty())
            atArrival(pack.header,party.characters.at(0),guest.header);
        if (options.fullParty) attachPartyMember(pack,guest,identity);
        else attachCompanion(pack,guest);
    }
    std::printf("companion=%zu\n",tags.size());
    return tags;
}

void convert(const data::Installation &game, AreaName area, const fs::path &folder,
             const fs::path &save, const Options &options)
{
    const auto are = game.read(std::string(area.resource)+".are");
    const auto layout = data::areaLayout(are);
    data::Character start{};
    data::Party party;
    if (!save.empty()) {
        party = data::readParty(game,save);
        require(party.layout == layout && world::equal(party.area,area.resource),
                "Saved roster belongs to a different campaign area");
    }
    if (save.empty() || options.waypointStart) start = arrival(are,area.arrival);
    else {
        // Match the hero's own placement regardless of the selected portrait.
        start = party.characters.at(options.withCompanion || options.savedPlayer ? 0 : party.selected);
    }
    data::Gff map(game.read(layout+".arl"),"ARL ");
    const auto grid = map.root().child(EnvAreaPathfindExport).child(AreaGridArea);
    const auto physics = grid.child(EnvStatPhys).blob(EnvStatPhysData);
    const auto bodies = collision::Area::decode(physics.p,physics.size);
    require(!bodies.actors.empty(), "Missing area collision");
    const auto scene = options.materialCulling ? loadWithMaterialCulling(game,layout) :
                                               scene::load(game,layout,false);
    Pack pack;
    pack.compressed = options.compressed;
    auto requestedMotions = options.motions;
    resolveMotionRows(game,requestedMotions);
    if (!options.avatarPlaceholder) pack.motionRequest = std::move(requestedMotions);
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
    if (options.placeables) addPlaceables(pack,game,area.resource,std::min(limit,256u));
    const auto playerLimit = options.maxTexture ? options.maxTexture : 256;
    if (options.savedPlayer) {
        const auto &profile = options.partySave.empty() ? save : options.partySave;
        PartyIdentity hero;
        savedCharacter(pack,game,profile,options.playerLod,playerLimit,options.fullParty ? &hero : nullptr);
        if (options.fullParty) startRoster(pack,hero);
        std::puts("saved_player=1");
    } else if (options.character) pack.character(game,options.playerLod,playerLimit);
    // A new game's selected avatar replaces the preview hero, including
    // every action track. Keep its normal walk and rest palettes so the
    // area can still load independently. Residents retain all requests.
    if (options.avatarPlaceholder) pack.motionRequest = std::move(requestedMotions);
    std::vector<std::string> companionTags;
    if (options.withCompanion) companionTags = addCompanions(pack,game,save,party,options);
    if (options.residentCount) {
        const auto lod = options.residentLod == data::nullRef ? options.playerLod : options.residentLod;
        const auto size = options.maxTexture ? std::min(options.maxTexture,128u) : 128;
        if (options.useAreaActors) {
            areaActors(pack,game,area.resource,companionTags,options.residentCount,lod,size,
                       options.optionalActors,options.inactiveActors,options.actorInstances,
                       options.residentMotionFps ? options.residentMotionFps : 30);
            pack.navigation(grid);
        } else if (save.empty()) {
            require(options.optionalActors,"Residents require an area-matched --save");
            std::puts("residents=0 reason=no-local-save");
        } else {
            residents(pack,game,save,party,options.residentCount,lod,size,options.optionalActors);
        }
    }
    if (!pack.motionRequest.empty() && (!options.avatarPlaceholder || pack.population.count)) {
        const auto &motions = pack.placeables.motions;
        require(!motions.empty(),"No requested full-body animations available");
        std::printf("motion_tracks=%zu motion_samples=%zu\n",motions.tracks.size(),motions.samples.size());
    }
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
    std::string selected = "all", resource, waypoint;
    Options options;
    std::vector<std::string> avatars;
    std::vector<Word> previews;
    bool localPreview = false;
    bool allAvatars = false;
    bool companionOnly = false, explicitLod = false;
    constexpr auto usage = "dao_vita_convert --game INSTALL --out FOLDER [--area forest|ruins|denerim "
                           "[--save FILE] [--with-companion] [--residents 1..12]] "
                           "[--static] [--bc] [--max-texture 64..2048] "
                           "[--player-lod 0|2|3] [--simplify] [--material-culling] [--packed-collision]\n"
                           "dao_vita_convert --game INSTALL --out FOLDER --resource AREA "
                           "(--waypoint TAG [--save FILE] | --save FILE) [render options]\n"
                           "Actor options include [--saved-player] [--with-companion] [--full-party] [--party-save FILE] "
                           "[--residents 1..12 | --area-actors 1..12 [--inactive-actors] [--actor-instances 1..52]] "
                           "[--resident-lod 0|2|3] [--resident-motion-fps 10..30] [--allow-missing-actors] [--placeables] "
                           "[--combat-motions] [--alternate-weapons] [--avatar-placeholder] "
                           "[--motion ROW_OR_NODE_OR_ANI] ... "
                           "[--actor-motion RECORD:ROW ...]\n"
                           "Paired clips: [--paired-motions] [--paired-actor RECORD ...] [--sync-appearance APR ...] "
                           "[--paired-motion-fps 10..30]\n"
                           "dao_vita_convert --game INSTALL --out WORLD (--dalish-avatars | --dalish-avatar KEY ...) "
                           "[--max-texture 64..2048] [--player-lod 0|2|3] [--alternate-weapons] [--motion ROW_OR_NODE_OR_ANI] ...\n"
                           "dao_vita_convert --game INSTALL --out WORLD --resource AREA "
                           "(--actor-preview RECORD ... | --placed-preview RECORD ... [--resident-motion-fps 10..30]) "
                           "[--player-lod 0|2|3] [--max-texture 64..2048] [--alternate-weapons] [--motion ROW_OR_NODE_OR_ANI] ...\n"
                           "dao_vita_convert --game INSTALL --out FOLDER --companion --save FILE "
                           "[--max-texture 64..2048] [--player-lod 0|2|3]";
    for (int i = 1; i < argc; ++i) {
        const std::string key = argv[i];
        if (key == "--help") { std::puts(usage); return 0; }
        if (key == "--static") { options.character = false; continue; }
        if (key == "--companion") { companionOnly = true; continue; }
        if (key == "--dalish-avatars") { allAvatars = true; continue; }
        if (key == "--with-companion") { options.withCompanion = true; continue; }
        if (key == "--full-party") {
            options.savedPlayer = options.withCompanion = options.fullParty = true;
            continue;
        }
        if (key == "--saved-player") { options.savedPlayer = true; continue; }
        if (key == "--allow-missing-actors") { options.optionalActors = true; continue; }
        if (key == "--inactive-actors") { options.inactiveActors = true; continue; }
        if (key == "--placeables") { options.placeables = true; continue; }
        if (key == "--combat-motions") { options.motions.combat = true; continue; }
        if (key == "--avatar-placeholder") { options.avatarPlaceholder = true; continue; }
        if (key == "--paired-motions") {
            options.motions.paired = options.motions.combat = true;
            continue;
        }
        if (key == "--alternate-weapons") {
            options.motions.alternateWeapons = options.motions.combat = true;
            continue;
        }
        if (key == "--bc") { options.compressed = true; continue; }
        if (key == "--simplify") { options.simplify = true; continue; }
        if (key == "--material-culling") { options.materialCulling = true; continue; }
        if (key == "--packed-collision") { options.packedCollision = true; continue; }
        if (i+1 == argc) throw std::invalid_argument("Option requires a value");
        const char *value = argv[++i];
        if (key == "--game") gamePath = value;
        else if (key == "--out") folder = value;
        else if (key == "--area") selected = value;
        else if (key == "--dalish-avatar") avatars.push_back(data::lower(value));
        else if (key == "--resource") resource = data::lower(value);
        else if (key == "--waypoint") waypoint = data::lower(value);
        else if (key == "--save") save = value;
        else if (key == "--motion") {
            require(dpl::motionName(value) && options.motions.names.size()<16,"Invalid or excessive motion names");
            options.motions.names.push_back(data::lower(value));
        }
        else if (key == "--actor-motion") {
            const auto end = value + std::strlen(value);
            Word record, row;
            const auto id = std::from_chars(value,end,record);
            require(id.ec==std::errc{} && id.ptr!=end && *id.ptr==':' && record<65536,
                    "Expected an actor record and animation row");
            const auto clip = std::from_chars(id.ptr+1,end,row);
            auto &rows = options.motions.actorRows[record];
            require(clip.ec==std::errc{} && clip.ptr==end && row && row!=data::nullRef &&
                    options.motions.actorRows.size()<=64 && rows.size()<32 && rows.insert(row).second,
                    "Invalid, duplicate or excessive actor motion");
            options.motions.combat = true;
        }
        else if (key == "--party-save") {
            require(*value, "Empty party save path");
            options.partySave = value;
            options.withCompanion = true;
        }
        else if (key == "--max-texture" || key == "--player-lod" || key == "--resident-lod" ||
                 key == "--residents" || key == "--area-actors" || key=="--actor-instances" ||
                 key == "--resident-motion-fps" || key=="--actor-preview" || key=="--placed-preview" ||
                 key=="--sync-appearance" || key=="--paired-actor" || key=="--paired-motion-fps") {
            Word number;
            const auto end = value + std::strlen(value);
            const auto parsed = std::from_chars(value,end,number);
            require(parsed.ec==std::errc{} && parsed.ptr==end,"Expected an unsigned integer");
            if (key=="--paired-motion-fps") {
                require(number>=10 && number<=30,"Expected paired pose rate from 10 through 30");
                options.motions.pairedPoseFps = number;
            } else if (key=="--sync-appearance") {
                auto &trees = options.motions.syncTrees;
                require(number<dpl::MotionTrack::partnerLimit && trees.size()<16 &&
                        trees.emplace(number,std::string{}).second,"Invalid or duplicate sync appearance");
            } else if (key=="--paired-actor") {
                auto &records = options.motions.pairedActors;
                require(number<65536 && records.size()<64 && records.insert(number).second,
                        "Invalid or duplicate paired actor");
                options.motions.combat = true;
            } else if (key=="--actor-preview" || key=="--placed-preview") {
                require(number<65536 && previews.size()<64,"Invalid actor preview record or count");
                require(previews.empty() || localPreview==(key=="--placed-preview"),
                        "Select travelling or placed previews separately");
                localPreview = key=="--placed-preview";
                previews.push_back(number);
            } else if (key=="--resident-motion-fps") {
                require(!options.residentMotionFps && number>=10 && number<=30,
                        "Expected one resident pose rate from 10 through 30");
                options.residentMotionFps = number;
            } else if (key=="--actor-instances") {
                require(!options.actorInstances && number && number<=dpl::extraActors,
                        "Expected 1 through 52 additional actor placements");
                options.actorInstances = number;
            } else if (key=="--residents" || key=="--area-actors") {
                require(!options.residentCount,"Select only one resident source");
                require(number>=1 && number<=Population::capacity,"Expected 1 through 12 residents");
                options.residentCount = number;
                options.useAreaActors = key=="--area-actors";
            } else if (key=="--player-lod" || key=="--resident-lod") {
                require(number==0 || number==2 || number==3,"Expected LOD 0, 2 or 3");
                if (key=="--resident-lod") options.residentLod = number;
                else {
                    options.playerLod = number;
                    explicitLod = true;
                }
            } else {
                require(number>=64 && number<=2048 && !(number&(number-1)),
                        "Expected a power-of-two texture limit between 64 and 2048");
                options.maxTexture = number;
            }
        }
        else throw std::invalid_argument("Unknown option "+key);
    }
    const bool actors = options.withCompanion || options.residentCount || options.savedPlayer;
    require(!options.avatarPlaceholder || (options.character && options.useAreaActors &&
            !options.savedPlayer && !options.withCompanion && !allAvatars &&
            avatars.empty() && previews.empty() && !companionOnly),
            "Avatar placeholder requires a solo preview hero and --area-actors");
    require(options.motions.syncTrees.empty() || options.motions.paired || !options.motions.pairedActors.empty(),
            "A sync appearance requires --paired-motions or --paired-actor");
    require((options.motions.pairedActors.empty() && options.motions.actorRows.empty()) ||
            options.useAreaActors || !previews.empty(),
            "Actor-specific motions require creature placements or previews");
    require(!options.motions.alternateWeapons || allAvatars || !avatars.empty() ||
            !previews.empty() || options.useAreaActors,
            "Alternate weapons require a Dalish avatar or placed creature templates");
    require(!options.residentMotionFps || localPreview || (options.useAreaActors && !options.motions.empty()),
            "Resident pose rate requires --placed-preview or --area-actors with motions");
    if (allAvatars || !avatars.empty() || !previews.empty()) {
        if (gamePath.empty() || folder.empty() || !save.empty() || actors || companionOnly ||
            !options.character || options.placeables || options.inactiveActors || options.actorInstances ||
            options.residentLod!=data::nullRef || options.optionalActors || options.materialCulling ||
            (!resource.empty() && previews.empty()) || !waypoint.empty() || selected!="all" ||
            (allAvatars && !avatars.empty()))
            throw std::invalid_argument(usage);
        const Word lod = explicitLod ? options.playerLod : 2;
        const Word size = options.maxTexture ? options.maxTexture : 256;
        if (!previews.empty()) {
            require(world::resourceName(resource) && !allAvatars && avatars.empty(),
                    "Actor previews require a source area");
            if (options.residentMotionFps) options.motions.poseFps = options.residentMotionFps;
            actorPreviews(data::Installation(gamePath),folder,resource,previews,options.motions,lod,size,
                          localPreview);
        } else dalishAvatars(data::Installation(gamePath),folder,std::move(avatars),options.motions,lod,size);
        return 0;
    }
    if (!resource.empty()) {
        require(world::resourceName(resource) && !companionOnly && selected=="all" &&
                (!save.empty() || !waypoint.empty()) && (save.empty() || waypoint.empty() || actors),
                "Select a resource and a waypoint or save. Using both requires actor options");
        options.waypointStart = !waypoint.empty();
        selected = resource;
    } else require(waypoint.empty(),"A waypoint requires --resource");
    const bool invalidCompanion = save.empty() || selected!="all" || !options.character ||
                                  options.simplify || options.packedCollision;
    if (gamePath.empty() || folder.empty() ||
        (!options.motions.empty() && (resource.empty() || !options.character || companionOnly)) ||
        (actors && (selected=="all" || !options.character || companionOnly)) ||
        (options.optionalActors && !options.withCompanion && !options.residentCount) ||
        (options.actorInstances && (resource.empty() || !options.useAreaActors)) ||
        (options.inactiveActors && !options.useAreaActors) ||
        (options.placeables && (companionOnly || resource.empty())) ||
        (options.savedPlayer && save.empty() && options.partySave.empty()) ||
        (options.residentLod!=data::nullRef && !options.residentCount) ||
        (!options.optionalActors && save.empty() &&
         ((options.residentCount && !options.useAreaActors) ||
          (options.withCompanion && options.partySave.empty()))) ||
        (companionOnly ? invalidCompanion : !save.empty() && selected=="all"))
        throw std::invalid_argument(usage);
    fs::create_directories(folder);
    data::Installation game(gamePath);
    if (!resource.empty()) {
        convert(game,{resource.c_str(),resource.c_str(),waypoint.c_str()},folder,save,options);
        return 0;
    }
    if (companionOnly) {
        Pack pack;
        pack.compressed = true;
        companion(pack,game,save,data::readParty(game,save),explicitLod ? options.playerLod : 2,
                  options.maxTexture ? options.maxTexture : 256);
        pack.write(folder/"companion",{});
        const auto &h = pack.header;
        std::printf("companion meshes=%u vertices=%u triangles=%u textures=%u pixels=%u "
                    "bones=%u frames=%u bytes=%llu\n",h.meshes,h.vertices,h.indices/3,h.textures,
                    h.textureBytes,h.bones,h.frames,
                    static_cast<unsigned long long>(fs::file_size(folder/"companion.dav")));
        return 0;
    }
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
