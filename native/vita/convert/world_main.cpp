#include "world.h"
#include "../area/collision_pack.h"
#include "data/save.h"
#include <Gff4/FieldIds.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <utility>

namespace dao::vita::convert {
namespace {
using namespace world;
using namespace Gff4::FieldId;
namespace fs = std::filesystem;

void write(const fs::path &file, const Bytes &data)
{
    std::ofstream out(file,std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.write(reinterpret_cast<const char *>(data.data()),std::streamsize(data.size()));
    out.close();
}

struct Layout {
    unsigned rooms=0, missingRooms=0, actors=0, shapes=0;
    std::size_t bytes=0;
    std::string state="missing";
};

Layout inspect(const data::Installation &game, const std::string &layout, const fs::path &out)
{
    Layout info;
    if (!game.contains(layout+".arl")) return info;
    info.state="unreadable";
    try {
        data::Gff map(game.read(layout+".arl"),"ARL ");
        auto root=map.root();
        // Use the exact same room-name precedence as scene::Builder.
        std::set<std::string> names;
        if (game.contains(layout+".rml")) names.insert(layout+".rml");
        for (auto row:root.children(EnvAreaRoomList)) {
            const auto key=data::lower(row.text(EnvRoomFile));
            if (key.empty()) continue;
            if (game.contains(key+"_0.rml")) names.insert(key+"_0.rml");
            else if (game.contains(key+".rml")) names.insert(key+".rml");
            else ++info.missingRooms;
        }
        info.rooms=unsigned(names.size());
        info.state="no_collision";
        const auto bytes=root.child(EnvAreaPathfindExport).child(AreaGridArea).child(EnvStatPhys)
                             .blob(EnvStatPhysData);
        auto area=collision::Area::decode(bytes.p,bytes.size);
        if (area.actors.empty()) return info;
        info.state="unpacked";
        for (const auto &body:area.actors) info.shapes+=unsigned(body.shapes.size());
        info.actors=unsigned(area.actors.size());
        const auto packed=packCollision(area);
        if (unpackCollision(packed.data(),packed.size()).actors.size()!=area.actors.size())
            throw std::runtime_error("Collision round trip changed actor count");
        if (packed.size()>16u<<20) {
            info.state="too_large";
            return info;
        }
        if (!out.empty()) write(out/(layout+".bin"),packed);
        info.bytes=packed.size();
        info.state="ready";
    } catch (const std::ios_base::failure &) {
        throw;
    } catch (const std::exception &e) {
        std::cerr<<layout<<" ("<<info.state<<") "<<e.what()<<'\n';
    }
    return info;
}

struct Entry {
    std::string name, tag, layout;
    ImportCounts counts;
    std::array<unsigned,9> objects{};
    std::set<std::string> waypoints, ambiguous;
    std::vector<std::pair<std::string,std::string>> transitions;
    std::size_t bytes=0;
};

Entry index(const Area &area, ImportCounts counts)
{
    Entry entry;
    entry.name=area.text(area.objects.front().resource);
    entry.tag=data::lower(std::string(area.text(area.objects.front().tag)));
    entry.layout=area.text(area.layout);
    entry.bytes=area.bytes();
    entry.counts=counts;
    for (const auto &o:area.objects) {
        ++entry.objects[unsigned(o.type)];
        if (o.type==Type::waypoint) {
            const auto tag=data::lower(std::string(area.text(o.tag)));
            if (!tag.empty() && !entry.waypoints.insert(tag).second) entry.ambiguous.insert(tag);
        }
        if (auto dest=area.configuredLink(o))
            entry.transitions.emplace_back(data::lower(std::string(dest.area)),
                                           data::lower(std::string(dest.waypoint)));
    }
    return entry;
}

int run(const fs::path &gameDir, const fs::path &destination, bool collision)
{
    data::Installation game(gameDir);
    const auto resources=game.list("",".are");
    if (resources.empty()) throw std::runtime_error("No campaign areas found");
    if (fs::exists(destination) || !fs::create_directories(destination))
        throw std::runtime_error("Choose a new directory for the private world data");
    const auto out=destination/"areas", bodies=destination/"collision";
    fs::create_directory(out);
    if (collision) fs::create_directory(bodies);
    std::vector<Entry> entries;
    std::map<std::string,Layout> layouts;
    std::map<std::string,std::set<std::size_t>> tags;
    std::size_t totalBytes=0, largest=0;
    for (const auto &file:resources) {
        const auto name=file.substr(0,file.size()-4);
        try {
            ImportCounts counts{};
            const auto area=importArea(game,name,counts);
            const auto bytes=area.encode();
            write(out/(name+".daw"),bytes);
            const auto reread=Area::decode(bytes.data(),bytes.size());
            auto entry=index(reread,counts);
            if (!layouts.count(entry.layout))
                layouts.emplace(entry.layout,inspect(game,entry.layout,collision ? bodies : fs::path{}));
            tags[entry.name].insert(entries.size());
            if (!entry.tag.empty()) tags[entry.tag].insert(entries.size());
            totalBytes+=bytes.size();
            largest=std::max(largest,bytes.size());
            entries.push_back(std::move(entry));
        } catch (const std::ios_base::failure &) {
            throw;
        } catch (const std::exception &e) {
            std::cerr<<name<<" (area) "<<e.what()<<'\n';
        }
    }
    std::ofstream report(destination/"coverage.csv");
    report.exceptions(std::ios::badbit|std::ios::failbit);
    report<<"area,layout,world_bytes,waypoints,triggers,placeables,creatures,stores,stages,sounds,reverb,"
            "missing_templates,missing_scripts,omitted_variables,rooms,missing_rooms,collision,"
            "static_actors,static_shapes,collision_bytes,links,unique_arrivals,world_map,unresolved\n";
    std::size_t links=0, resolved=0, worldMap=0, withGraphics=0, withCollision=0;
    unsigned scripts=0, templates=0, omitted=0;
    for (const auto &entry:entries) {
        unsigned valid=0, travel=0;
        for (const auto &[target,waypoint]:entry.transitions) {
            if (target=="world_map") { ++travel; continue; }
            const auto it=tags.find(target);
            if (it==tags.end() || it->second.size()!=1 || waypoint.empty()) continue;
            auto &other=entries.at(*it->second.begin());
            if (other.waypoints.count(waypoint) && !other.ambiguous.count(waypoint)) ++valid;
        }
        const auto &m=layouts.at(entry.layout);
        const auto &c=entry.counts;
        report<<entry.name<<','<<entry.layout<<','<<entry.bytes;
        for (unsigned i=1; i<entry.objects.size(); ++i) report<<','<<entry.objects[i];
        report<<','<<c.missingTemplates<<','<<c.missingScripts<<','<<c.unhandledVariables
              <<','<<m.rooms<<','<<m.missingRooms<<','<<m.state<<','<<m.actors<<','<<m.shapes
              <<','<<m.bytes<<','<<entry.transitions.size()<<','<<valid<<','<<travel
              <<','<<entry.transitions.size()-valid-travel<<'\n';
        links+=entry.transitions.size(); resolved+=valid; worldMap+=travel;
        if (m.rooms && !m.missingRooms) ++withGraphics;
        if (m.state=="ready") ++withCollision;
        scripts+=c.missingScripts; templates+=c.missingTemplates; omitted+=c.unhandledVariables;
    }
    report.close();
    std::cout<<"area records "<<entries.size()<<"/"<<resources.size()<<", layouts "<<layouts.size()
             <<", with room references present "<<withGraphics<<", with packed collision "<<withCollision
             <<"\nlinks "<<links<<", unique arrivals "<<resolved<<", world map "<<worldMap
             <<", unresolved "<<links-resolved-worldMap<<"\nworld bytes "<<totalBytes
             <<", largest "<<largest<<", unavailable templates "<<templates<<", unavailable scripts "
             <<scripts<<", omitted variables "<<omitted<<'\n';
    return entries.size()==resources.size() ? 0 : 2;
}
} // namespace
} // namespace dao::vita::convert

int main(int argc,char **argv) try
{
    if (argc<3 || argc>4 || (argc==4 && std::string_view(argv[3])!="--collision"))
        throw std::invalid_argument("Usage: dao_world_collect INSTALL NEW_DIRECTORY [--collision]");
    return dao::vita::convert::run(argv[1],argv[2],argc==4);
} catch (const std::exception &error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
