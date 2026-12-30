#include "pack.h"

#include <Gff4/FieldIds.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <tuple>
#include <zlib.h>

namespace dao::vita::convert {
namespace fs = data::fs;
namespace {
using data::View;
using namespace Gff4::FieldId;
using glm::vec3;

void require(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

template<class T>
void writeVector(std::ofstream &out, const std::vector<T> &data)
{
    if (!data.empty()) out.write(reinterpret_cast<const char *>(data.data()),data.size()*sizeof(T));
}

void writePlaceables(std::ofstream &out, const dpl::Data &d, const std::vector<Instance> &instances,
                     const Population &rigs, const std::vector<Palette> &palettes)
{
    dpl::Header h{};
    h.instanceChecksum = Word(crc32(0,reinterpret_cast<const std::uint8_t *>(instances.data()),
                                     Word(instances.size()*sizeof(Instance))));
    Bytes data(sizeof(h));
    const auto put = [&](const auto *src, std::size_t count) {
        const auto width = sizeof(*src);
        require(count<=(dpl::byteLimit-data.size())/width,"Placeable data exceeds 4 MiB");
        const auto at = data.size();
        data.resize(at+count*width);
        if (count) std::memcpy(data.data()+at,src,count*width);
    };
    const auto append = [&](const auto &table, Word &count) {
        put(table.data(),table.size());
        count = Word(table.size());
    };
    append(d.objects,h.objects);
    append(d.models,h.models);
    append(d.tracks,h.tracks);
    append(d.samples,h.samples);
    append(d.points,h.points);
    append(d.boxes,h.boxes);
    if (!d.actors.empty()) {
        require(rigs.count && d.actors.size()<=dpl::extraActors,"Invalid shared actors");
        dpl::ActorTable table{};
        table.count = Word(d.actors.size());
        table.populationChecksum = Word(crc32(0,reinterpret_cast<const std::uint8_t *>(&rigs),sizeof(rigs)));
        put(&table,1);
        put(d.actors.data(),d.actors.size());
    }
    if (!d.navigation.empty()) {
        require(rigs.count,"Navigation requires residents");
        auto table = d.navigation.header();
        table.populationChecksum = Word(crc32(0,reinterpret_cast<const std::uint8_t *>(&rigs),sizeof(rigs)));
        put(&table,1);
        put(d.navigation.cells().data(),table.count);
    }
    if (!d.motions.empty()) {
        dpl::MotionHeader table{};
        require(!palettes.empty() && d.motions.tracks.size()<=dpl::Motions::limit,"Invalid motion set");
        table.tracks = Word(d.motions.tracks.size());
        table.samples = Word(d.motions.samples.size());
        table.events = Word(d.motions.events.size());
        table.paletteChecksum = Word(crc32(0,reinterpret_cast<const std::uint8_t *>(palettes.data()),
                                           Word(palettes.size()*sizeof(Palette))));
        put(&table,1);
        put(d.motions.tracks.data(),table.tracks);
        put(d.motions.samples.data(),table.samples);
        put(d.motions.events.data(),table.events);
    }
    h.bytes = Word(data.size());
    std::memcpy(data.data(),&h,sizeof(h));
    h.checksum = Word(crc32(0,data.data()+12,h.bytes-12));
    std::memcpy(data.data(),&h,sizeof(h));
    writeVector(out,data);
}
} // namespace

void Pack::navigation(data::Gff::Record grid)
{
    if (!population.count || !grid.has(AreaGridData) || !grid.has(AreaGridHeight)) return;
    dpl::GridHeader h;
    h.columns = grid.number(AreaGridNbColumns);
    h.rows = grid.number(AreaGridNbRows);
    const auto kinds = grid.blob(AreaGridData);
    const auto heights = grid.shorts(AreaGridHeight);
    if (!kinds.size || !heights.size) return;
    require(h.columns && h.rows && h.columns<=dpl::NavigationGrid::limit && h.rows<=dpl::NavigationGrid::limit &&
            kinds.size==h.columns*h.rows && heights.size==kinds.size*2,"Invalid pathfinding grid dimensions");
    h.cell = grid.get<float>(AreaGridCellSize);
    if (grid.has(AreaGridCellPadding)) h.padding = grid.get<float>(AreaGridCellPadding);
    if (!grid.has(AreaGridCellPadding) || std::isnan(h.padding)) h.padding = h.cell*.5f;
    h.cell = std::max(h.cell,.01f);
    const auto origin = grid.get<std::array<float,3>>(AreaGridBasePos);
    h.originX = origin[0];
    h.originY = origin[1];
    std::vector<dpl::GridRun> runs;
    for (Word j=0; j<h.rows; ++j) {
        for (Word i=0; i<h.columns; ++i) {
            const auto index = j*h.columns+i;
            const auto kind = kinds.p[index]&15u;
            const auto height = heights.get<std::int16_t>(2*index);
            const auto end = std::uint16_t((i<<4)|kind);
            if (i && runs.back().kind()==kind && runs.back().height==height) {
                runs.back().lastAndKind = end;
            } else {
                require(runs.size()<dpl::byteLimit/sizeof(dpl::GridRun),"Oversized pathfinding grid");
                runs.push_back({end,height});
            }
        }
    }
    placeables.navigation = dpl::NavigationGrid(h,std::move(runs));
    meshes.at(population.residents[0].actor.firstMesh).flags |= navigationGrid;
}

Vertex vertex(const gfx::Vertex &v)
{
    auto n = vec3(v.nx,v.ny,v.nz);
    n /= std::sqrt(std::max(1.e-10f,glm::dot(n,n)));
    const auto uv = glm::packHalf2x16({v.u,v.v});
    require((uv & 0x7c00u) != 0x7c00u && (uv & 0x7c000000u) != 0x7c000000u,"UV exceeds half-float range");
    const auto unit = [](float x) { return std::int8_t(std::lround(glm::clamp(x,-1.f,1.f)*127)); };
    return {v.x,v.y,v.z,v.rgba,std::uint16_t(uv),std::uint16_t(uv>>16),unit(n.x),unit(n.y),unit(n.z),0};
}

// Match the scene builder's one-based lexical room order with the original
// collision IDs. Outdoor chunks do not use indoor visibility. A missing room
// assignment, or a room with no explicit visibility data, stays conservative.
void Pack::visibility(const data::Installation &game, const std::string &layout, data::Gff::Record area)
{
    if (area.has(EnvAreaChunkIsChunk) && area.number(EnvAreaChunkIsChunk)) return;
    const auto entries = area.children(EnvAreaRoomList);
    if (entries.size() > 32) return;
    std::map<std::string,std::int32_t> files;
    if (game.contains(layout+".rml")) files.emplace(layout+".rml",-1);
    for (auto entry : entries) {
        auto name = data::lower(entry.text(EnvRoomFile));
        if (name.empty()) continue;
        if (game.contains(name+"_0.rml")) name += "_0";
        if (!game.contains(name+".rml")) continue;
        files.emplace(name+".rml",entry.get<std::int32_t>(EnvRoomID));
    }
    std::map<std::int32_t,Word> masks;
    roomMasks.push_back(0);
    for (const auto &[name,id] : files) {
        if (id < 0) { roomMasks.push_back(0); continue; }
        const Word bit = Word(1) << rooms.size();
        require(masks.emplace(id,bit).second,"Duplicate collision room ID");
        rooms.push_back({id,bit});
        roomMasks.push_back(bit);
    }
    const Word all = rooms.size()==32 ? ~Word(0) : (Word(1)<<rooms.size())-1;
    size_t i = 0;
    for (const auto &[name,id] : files) {
        if (id<0) continue;
        auto bytes = game.read(name);
        const View file{bytes.data(),bytes.size()};
        const size_t offset = file.word(24);
        const auto body = file.sub(offset,file.size-offset);
        data::Gff room(std::move(bytes),"RML ");
        auto root = room.root();
        auto &visible = rooms.at(i++).visibleMask;
        if (!root.has(EnvRoomVisibilityList)) { visible = all; continue; }
        require(root.kind(EnvRoomVisibilityList)==0x80000005u,"Expected a room visibility list");
        const size_t start = root.get<Word>(EnvRoomVisibilityList);
        if (start == data::nullRef || !body.word(start)) { visible = all; continue; }
        const auto ids = body.sub(start+4,size_t(body.word(start))*4);
        for (size_t at = 0; at < ids.size; at+=4) {
            const auto target = masks.find(ids.get<std::int32_t>(at));
            if (target != masks.end()) visible |= target->second;
        }
    }
}

// Split only on triangle boundaries. Remapping the referenced vertices of
// each draw keeps indices local, including vertices straddling the split.
void Pack::geometry(const gfx::Geometry &g, Word first, Word count, Word tex, Word flags,
                    std::vector<Word> &local, const std::vector<Skin> *weights)
{
    require(count && count%3 == 0 && size_t(first)+count <= g.indices.size(),"Invalid triangle list");
    Word cursor = 0;
    while (cursor < count) {
        Mesh m{Word(vertices.size()),0,Word(indices.size()),0,tex,flags};
        if (weights) m.firstSkin = Word(skins.size());
        const Word start = cursor;
        while (cursor < count) {
            const auto *triangle = g.indices.data()+first+cursor;
            Word added = 0;
            for (int i = 0; i < 3; ++i) added += local.at(triangle[i]) == data::nullRef;
            if (m.vertexCount + added > maxMeshVertices) break;
            for (int i = 0; i < 3; ++i) {
                const Word index = triangle[i];
                auto &mapped = local[index];
                if (mapped == data::nullRef) {
                    mapped = m.vertexCount++;
                    vertices.push_back(vertex(g.vertices.at(index)));
                    if (weights) skins.push_back(weights->at(index));
                }
                indices.push_back(std::uint16_t(mapped));
            }
            cursor += 3;
        }
        for (Word i = start; i < cursor; ++i) local[g.indices[size_t(first)+i]] = data::nullRef;
        m.indexCount = cursor-start;
        meshes.push_back(m);
    }
}

void Pack::scenery(const scene::Scene &scene, Word maxSize)
{
    const auto &g = scene.geometry;
    using ImageKey = std::tuple<Word,Word,Word,Word,float>;
    std::map<ImageKey, std::pair<Word,bool>> images;
    std::map<std::tuple<Word,Word,Word,Word>,std::pair<Word,Word>> meshesByDraw;
    std::vector<Word> local(g.vertices.size(),data::nullRef);
    for (const auto &obj : scene.objects) {
        const auto &d = obj.draw;
        const bool blend = d.transform.normal[3]>0;
        const ImageKey image{d.texture,d.maps[0],d.maps[1],blend ? d.maps[2] : 0,d.transform.normal[3]};
        auto [it, inserted] = images.try_emplace(image);
        if (inserted) {
            const auto &source = g.textures.at(d.texture);
            const bool alpha = !blend && cutoutTexture(source);
            const Word id = blend ? texture(terrain(g,d,maxSize),maxSize,false) : texture(source,maxSize,alpha);
            it->second = {id,alpha};
        }
        const auto [tex,alpha] = it->second;
        Word flags = 0;
        if (alpha) flags |= cutout;
        if (obj.billboard) flags |= billboard;
        if (d.cull==gfx::Cull::none) flags |= twoSided;
        const auto key = std::make_tuple(d.first,d.count,tex,flags);
        auto [entry, fresh] = meshesByDraw.try_emplace(key);
        if (fresh) {
            const Word begin = Word(meshes.size());
            geometry(g,d.first,d.count,tex,flags,local);
            entry->second = {begin,Word(meshes.size())};
        }
        Instance instance{};
        std::copy_n(glm::value_ptr(obj.model),16,instance.model);
        std::copy_n(glm::value_ptr(obj.center),3,instance.center);
        instance.radius = obj.radius;
        instance.nearDistance = obj.nearDistance;
        instance.farDistance = obj.farDistance;
        instance.tint = color(lighting(scene,obj));
        if (!roomMasks.empty()) instance.roomMask = roomMasks.at(obj.room);
        for (Word i = entry->second.first; i < entry->second.second; ++i) {
            instance.mesh = i;
            instances.push_back(instance);
        }
    }
}

void Pack::write(const fs::path &file, View physics)
{
    const Word endian = 1;
    require(*reinterpret_cast<const unsigned char *>(&endian) == 1, "Converter requires a little-endian host");
    auto &h = header;
    const bool characterOnly = !physics.p && !physics.size;
    const bool crowd = hasPopulation(h.version);
    const bool extended = hasRoster(h.version);
    const bool party = extended ? roster.count>1 : hasPartyMember(h.version);
    require(validActorDimensions(h.height,h.radius) &&
            (!party || validActorDimensions(member.height,member.radius)),"Invalid actor dimensions");
    require(extended ? (!characterOnly && roster.valid() && h.bones && h.frames>=2) : !roster.count,
            "Invalid saved party roster");
    Word first = party ? member.firstMesh : 0, bone = 0;
    const auto nextRig = [&](const PartyMember &actor) {
        require(validActorDimensions(actor.height,actor.radius) &&
                actor.firstMesh>first && actor.firstMesh<meshes.size() &&
                actor.firstBone>bone && actor.firstBone<=bone+256 && actor.firstBone<h.bones &&
                (bone || !party || actor.firstBone>member.firstBone),"Invalid actor bounds");
        first = actor.firstMesh;
        bone = actor.firstBone;
    };
    for (Word slot=2; slot<roster.count; ++slot) nextRig(roster.extra[slot-2]);
    if (crowd) {
        require(!characterOnly && population.count && population.count<=Population::capacity && h.frames<=64,
                "Invalid resident count");
        for (Word i = 0; i < population.count; ++i) {
            const auto &entry = population.residents[i];
            nextRig(entry.actor);
            require(entry.seconds>0 && std::isfinite(entry.seconds),"Invalid resident duration");
        }
    }
    require(h.bones-bone<=256,"Actor exceeds byte bone range");
    require(supportedAreaVersion(h.version) &&
            (!party ||
             (!characterOnly && member.firstMesh && member.firstMesh < meshes.size() &&
              member.firstBone && member.firstBone < h.bones)), "Invalid party metadata");
    if (characterOnly) {
        require(rooms.empty() && h.bones && h.frames >= 2 && skins.size() == vertices.size() &&
                instances.size() == meshes.size() &&
                std::all_of(meshes.begin(),meshes.end(),[](const Mesh &m){ return m.flags & player; }),
                "A standalone character requires only skinned meshes");
    }
    require(pixels.size()<=56*1024*1024,"Texture payload exceeds 56 MiB, use --bc or reduce --max-texture");
    require(!meshes.empty() && meshes.size() <= 8192 && instances.size() <= 32768 &&
            vertices.size() <= 1500000 && indices.size() <= 6000000 && textures.size() <= 2048 &&
            rooms.size() <= 32 && h.bones <= (crowd || extended ? 2048u : 256u) && h.frames <= 600 &&
            (characterOnly || (physics.p && physics.size >= 16 && physics.size <= 16*1024*1024)),
            "Area exceeds handheld limits");
    h.rooms = Word(rooms.size());
    h.meshes = Word(meshes.size());
    h.instances = Word(instances.size());
    h.textures = Word(textures.size());
    h.vertices = Word(vertices.size());
    h.indices = Word(indices.size());
    h.skins = Word(skins.size());
    h.textureBytes = Word(pixels.size());
    h.collisionBytes = Word(physics.size);
    h.collisionCrc32 = characterOnly ? 0 : Word(crc32(0,physics.p,h.collisionBytes));
    require(palettes.size() == size_t(h.frames)*h.bones, "Animation palette length mismatch");
    for (const auto &m : meshes) {
        require(m.vertexCount && m.vertexCount <= maxMeshVertices &&
                size_t(m.firstVertex)+m.vertexCount <= vertices.size() &&
                size_t(m.firstIndex)+m.indexCount <= indices.size() &&
                m.texture < textures.size(), "Invalid mesh range");
        for (Word i = 0; i < m.indexCount; ++i)
            require(indices[size_t(m.firstIndex)+i] < m.vertexCount,"Invalid local mesh index");
        if (m.flags & player)
            require(size_t(m.firstSkin)+m.vertexCount <= skins.size(),"Invalid skin range");
    }
    const auto base = file.string();
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    if (!characterOnly) {
        out.open(base+".bin.part",std::ios::binary);
        out.write(reinterpret_cast<const char *>(physics.p),physics.size);
        out.close();
    }
    if (!placeables.empty()) {
        out.open(base+".dpl.part",std::ios::binary);
        writePlaceables(out,placeables,instances,population,palettes);
        out.close();
    }
    out.open(base+".dav.part",std::ios::binary);
    out.write(reinterpret_cast<const char *>(&h),sizeof(h));
    writeVector(out,meshes);
    writeVector(out,instances);
    writeVector(out,textures);
    writeVector(out,vertices);
    writeVector(out,indices);
    if (indices.size() & 1) out.write("\0\0",2);
    writeVector(out,skins);
    writeVector(out,palettes);
    writeVector(out,rooms);
    if (hasPartyMember(h.version))
        out.write(reinterpret_cast<const char *>(&member),sizeof(member));
    if (extended) out.write(reinterpret_cast<const char *>(&roster),sizeof(roster));
    if (crowd) out.write(reinterpret_cast<const char *>(&population),sizeof(population));
    writeVector(out,pixels);
    require(out.tellp() <= std::streamoff(80*1024*1024),"Area exceeds 80 MiB file limit");
    out.close();
    if (!characterOnly) fs::rename(base+".bin.part",base+".bin");
    if (!placeables.empty()) fs::rename(base+".dpl.part",base+".dpl");
    fs::rename(base+".dav.part",base+".dav");
}
} // namespace dao::vita::convert
