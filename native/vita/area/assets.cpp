#include "assets.h"
#include "formation.h"
#include "../world/area.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace dao::vita {
namespace {
constexpr unsigned MiB = 1u << 20;
void require(bool value, const char *message)
{
    if (!value) throw std::runtime_error(message);
}

// UTC names alone do not distinguish local equipment and appearance
// overrides. Share a rig only after comparing the complete converted
// character, including the held pose, action samples and event timeline.
template <class T>
bool sameRows(const std::vector<T> &a, const std::vector<T> &b)
{
    static_assert(std::is_trivially_copyable_v<T>);
    return a.size()==b.size() && (a.empty() || !std::memcmp(a.data(),b.data(),a.size()*sizeof(T)));
}

bool sameCharacter(const AssetPack &a, const AssetPack &b)
{
    const auto &x = a.placeables.motions;
    const auto &y = b.placeables.motions;
    return !std::memcmp(&a.header,&b.header,sizeof(Header)) &&
           sameRows(a.meshes,b.meshes) && sameRows(a.instances,b.instances) &&
           sameRows(a.textures,b.textures) && sameRows(a.texels,b.texels) &&
           sameRows(a.vertices,b.vertices) && sameRows(a.indices,b.indices) &&
           sameRows(a.skins,b.skins) && sameRows(a.palettes,b.palettes) &&
           sameRows(x.tracks,y.tracks) && sameRows(x.samples,y.samples) && sameRows(x.events,y.events);
}

struct File {
    explicit File(const std::string &path)
        : file(std::fopen(path.c_str(), "rb"), &std::fclose)
    {
        require(bool(file), "AREA FILE MISSING");
        require(!std::fseek(file.get(), 0, SEEK_END), "AREA SEEK FAILED");
        const long length = std::ftell(file.get());
        require(length > 0 && length <= 80 * long(MiB), "AREA SIZE INVALID");
        size = std::uint32_t(length);
        require(!std::fseek(file.get(), 0, SEEK_SET), "AREA SEEK FAILED");
    }
    void read(void *dst, std::size_t n)
    {
        if (n) require(std::fread(dst, 1, n, file.get()) == n, "SHORT AREA READ");
    }
    template<class T> void read(std::vector<T> &v, std::size_t n)
    {
        v.resize(n);
        read(v.data(), n * sizeof(T));
    }
    std::unique_ptr<std::FILE, decltype(&std::fclose)> file;
    std::uint32_t size = 0;
};

bool coord(float v) { return std::isfinite(v) && std::abs(v) <= 1.e6f; }
template<std::size_t N> bool valid(const float (&p)[N])
{
    return std::all_of(p, p + N, coord);
}

std::size_t packedBytes(const Header &h)
{
    return sizeof(Header) + h.meshes*sizeof(Mesh) + h.instances*sizeof(Instance) +
        h.textures*sizeof(Texture) + h.vertices*sizeof(Vertex) + (h.indices+h.indices%2)*2 +
        h.skins*sizeof(Skin) + h.frames*h.bones*sizeof(Palette) + h.rooms*sizeof(Room) +
        (hasPartyMember(h.version) ? sizeof(PartyMember) : 0) +
        (hasRoster(h.version) ? sizeof(PartyRoster) : 0) +
        (hasPopulation(h.version) ? sizeof(Population) : 0) + h.textureBytes;
}

void checkHeader(const Header &h, std::uint32_t size)
{
    const bool populated = hasPopulation(h.version);
    require(std::memcmp(h.magic, Header{}.magic, 8) == 0 && supportedAreaVersion(h.version),
            "INCOMPATIBLE AREA");
    require(h.meshes && h.meshes <= 8192 && h.instances && h.instances <= 32768 &&
            h.vertices && h.vertices <= 1500000 && h.indices && h.indices <= 6000000 &&
            h.textures && h.textures <= 2048 && h.textureBytes <= 56 * MiB &&
            h.skins <= h.vertices && h.bones <= (populated || hasRoster(h.version) ? 2048u : 256u) &&
            h.frames <= (populated ? 64u : 600u) && h.rooms <= 32 &&
            (h.skins ? (h.bones && h.frames) : !h.bones && !h.frames) &&
            h.collisionBytes >= 16 && h.collisionBytes <= 16 * MiB,
            "AREA LIMIT EXCEEDED");
    require(packedBytes(h) == size, "AREA SIZE MISMATCH");
    require(valid(h.spawn) && coord(h.yaw) && h.height > 0 && h.height <= 6 &&
            h.radius > 0 && h.radius <= 3 && h.fps > 0 && h.fps <= 240 &&
            valid(h.sky) && valid(h.sun) && valid(h.ambient) && valid(h.direct), "INVALID AREA METADATA");
}

bool range(std::uint32_t first, std::uint32_t count, std::uint32_t size)
{
    return count && first <= size && count <= size - first;
}

template<typename T>
void release(std::vector<T> &buffer) { std::vector<T>().swap(buffer); }
} // namespace

const char *areaName(AreaId area)
{
    switch (area) {
    case AreaId::forest: return "forest";
    case AreaId::ruins: return "ruins";
    case AreaId::denerim: return "denerim";
    }
    throw std::invalid_argument("UNKNOWN AREA");
}
const char *areaTitle(AreaId area)
{
    switch (area) {
    case AreaId::forest: return "FOREST CLEARING";
    case AreaId::ruins: return "ELVEN RUINS";
    case AreaId::denerim: return "DENERIM MARKET";
    }
    return "AREA";
}

std::uint32_t crc32(const void *data, std::size_t length)
{
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> lut{};
        for (std::uint32_t i = 0; i < lut.size(); ++i) {
            auto x = i;
            for (unsigned j = 0; j < 8; ++j) x = (x >> 1) ^ ((x & 1) ? 0xedb88320u : 0u);
            lut[i] = x;
        }
        return lut;
    }();
    const auto *src = static_cast<const std::uint8_t *>(data);
    std::uint32_t value = ~0u;
    for (std::size_t i = 0; i < length; ++i) value = table[(src[i] ^ value) & 255] ^ (value >> 8);
    return ~value;
}

dpl::Data dpl::Data::read(const std::string &path, const std::vector<Mesh> &meshes,
                          const std::vector<Instance> &instances, const Population &population,
                          const std::vector<Palette> &palettes)
{
    File file(path);
    require(file.size>=sizeof(dpl::Header) && file.size<=byteLimit,"INVALID PLACEABLE SIZE");
    std::vector<std::uint8_t> bytes;
    file.read(bytes,file.size);
    return decode(bytes,meshes,instances,population,palettes);
}

dpl::Data dpl::Data::decode(const std::vector<std::uint8_t> &bytes, const std::vector<Mesh> &meshes,
                            const std::vector<Instance> &instances, const Population &population,
                            const std::vector<Palette> &palettes)
{
    require(bytes.size()>=sizeof(dpl::Header) && bytes.size()<=byteLimit,"INVALID PLACEABLE SIZE");
    dpl::Header h{};
    std::memcpy(&h,bytes.data(),sizeof(h));
    require(!std::memcmp(h.magic,"DPL1",4) && h.bytes==bytes.size() &&
            crc32(bytes.data()+12,h.bytes-12)==h.checksum &&
            crc32(instances.data(),instances.size()*sizeof(Instance))==h.instanceChecksum,
            "PLACEABLE TABLE MISMATCH");
    Data d;
    std::size_t cursor = sizeof(h);
    auto read = [&](auto &table, unsigned count) {
        const auto width = sizeof(table.front());
        require(count<=(bytes.size()-cursor)/width,"SHORT PLACEABLE TABLE");
        table.resize(count);
        if (count) std::memcpy(table.data(),bytes.data()+cursor,count*width);
        cursor += count*width;
    };
    read(d.objects,h.objects);
    read(d.models,h.models);
    read(d.tracks,h.tracks);
    read(d.samples,h.samples);
    read(d.points,h.points);
    read(d.boxes,h.boxes);
    const auto next = [&](const char *name) {
        return bytes.size()-cursor>=4 && !std::memcmp(bytes.data()+cursor,name,4);
    };
    const auto matchesRoster = [&](Word checksum) {
        return population.count && population.count<=Population::capacity &&
               crc32(&population,sizeof(population))==checksum;
    };
    if (next("ACT1")) {
        ActorTable table;
        require(bytes.size()-cursor>=sizeof(table),"SHORT ACTOR PLACEMENTS");
        std::memcpy(&table,bytes.data()+cursor,sizeof(table));
        cursor += sizeof(table);
        require(table.count && table.count<=extraActors && matchesRoster(table.populationChecksum),
                "ACTOR PLACEMENT ROSTER MISMATCH");
        read(d.actors,table.count);
    }
    if (next("NAV1")) {
        GridHeader table;
        require(bytes.size()-cursor>=sizeof(table),"SHORT NAVIGATION HEADER");
        std::memcpy(&table,bytes.data()+cursor,sizeof(table));
        cursor += sizeof(table);
        const auto mesh = population.residents[0].actor.firstMesh;
        require(matchesRoster(table.populationChecksum) && mesh<meshes.size() &&
                (meshes[mesh].flags&navigationGrid),"NAVIGATION ROSTER MISMATCH");
        std::vector<GridRun> runs;
        read(runs,table.count);
        d.navigation = NavigationGrid(table,std::move(runs));
    }
    if (next("MOT1")) {
        MotionHeader table;
        require(bytes.size()-cursor>=sizeof(table),"SHORT MOTION HEADER");
        std::memcpy(&table,bytes.data()+cursor,sizeof(table));
        cursor += sizeof(table);
        require(table.tracks && table.tracks<=Motions::limit && table.samples && !palettes.empty() &&
                crc32(palettes.data(),palettes.size()*sizeof(Palette))==table.paletteChecksum,
                "MOTION PALETTE MISMATCH");
        read(d.motions.tracks,table.tracks);
        read(d.motions.samples,table.samples);
        read(d.motions.events,table.events);
    }
    require(std::count_if(meshes.begin(),meshes.end(),[](const Mesh &m) {
        return (m.flags&navigationGrid)!=0;
    })==!d.navigation.empty(),"UNBOUND NAVIGATION GRID");
    require(cursor==bytes.size() && !d.empty() && h.objects<=instances.size() &&
            bool(h.models)==bool(h.objects) && h.models<=h.objects,"PLACEABLE TABLE SIZE");
    std::array<Word,Population::capacity> owners;
    owners.fill(~0u);
    for (const auto &actor : d.actors) {
        require(actor.rig<population.count && actor.record!=~0u && actor.sourceRecord!=~0u &&
                actor.sourceRecord!=actor.record && actor.active<=1 && valid(actor.feet) && coord(actor.yaw),
                "INVALID ACTOR PLACEMENT");
        auto &owner = owners[actor.rig];
        require(owner==~0u || owner==actor.sourceRecord,"INCONSISTENT SHARED RIG");
        owner = actor.sourceRecord;
        for (const auto &other : d.actors)
            require(actor.record!=other.sourceRecord && (&actor==&other || actor.record!=other.record),
                    "DUPLICATE ACTOR PLACEMENT");
    }
    std::ptrdiff_t markedRigs = 0;
    for (unsigned i=0; i<owners.size(); ++i) {
        if (owners[i]==~0u) continue;
        const auto mesh = population.residents[i].actor.firstMesh;
        require(mesh<meshes.size() && (meshes[mesh].flags&sharedResident),"UNMARKED SHARED RIG");
        ++markedRigs;
    }
    require(std::count_if(meshes.begin(),meshes.end(),[](const Mesh &m) {
        return (m.flags&sharedResident)!=0;
    })==markedRigs,"UNBOUND SHARED RIG");
    const auto transform = [](const Transform &v) {
        float norm = 0;
        for (float x : v.rotation) norm += x*x;
        return valid(v.translation) && norm>.999f && norm<1.001f && v.scale>0 && v.scale<=100;
    };
    for (const auto &v : d.samples) require(transform(v),"INVALID PLACEABLE POSE");
    for (const auto &p : d.points) require(coord(p.x) && coord(p.y) && coord(p.z),"INVALID USE POINT");
    for (const auto &b : d.boxes)
        require(transform(b.local) && valid(b.half) && b.half[0]>0 && b.half[1]>0 && b.half[2]>0,
                "INVALID DOOR BOUNDS");
    unsigned tracks = 0, points = 0, boxes = 0;
    for (const auto &m : d.models) {
        require(m.states && m.states<=32 && m.parts && m.parts<=64 &&
                m.firstTrack==tracks && range(tracks,m.states*m.states,h.tracks) &&
                m.firstPoint==points && m.points<=h.points-points &&
                m.firstBox==boxes && m.boxes<=h.boxes-boxes,"INVALID PLACEABLE MODEL");
        for (unsigned a=0; a<m.states; ++a) for (unsigned b=0; b<m.states; ++b) {
            const auto &t = d.track(m,a,b);
            require(t.blocks<=1 && t.frames<=512 &&
                    (!t.frames || range(t.firstSample,t.frames*m.parts,h.samples)) &&
                    (a==b ? t.frames==1 && t.seconds==0 :
                     (!t.frames && t.seconds==0) || (t.frames>=2 && t.seconds>0 && t.seconds<=15)),
                    "INVALID PLACEABLE ANIMATION");
        }
        tracks += m.states*m.states;
        points += m.points;
        boxes += m.boxes;
    }
    require(tracks==h.tracks && points==h.points && boxes==h.boxes,"UNUSED PLACEABLE DATA");
    const auto marked = [&](std::size_t i) {
        require(instances[i].mesh<meshes.size(),"INVALID PLACEABLE MESH");
        return meshes[instances[i].mesh].flags & placeable;
    };
    unsigned first = 0;
    while (first<instances.size() && !marked(first)) ++first;
    for (unsigned i=0; i<h.objects; ++i) {
        const auto &o = d.objects[i];
        require((!i || o.record>d.objects[i-1].record) && o.model<h.models &&
                o.active<=1 && valid(o.feet) && coord(o.yaw) && o.radius>0 && coord(o.radius),
                "INVALID PLACEABLE OBJECT");
        const auto &m = d.models[o.model];
        require(o.firstInstance==first && o.state<m.states && range(first,m.parts,unsigned(instances.size())),
                "INVALID PLACEABLE RANGE");
        for (unsigned j=0; j<m.parts; ++j) require(marked(first++),"MISSING PLACEABLE MESH");
    }
    while (first<instances.size()) require(!marked(first++),"UNBOUND PLACEABLE MESH");
    return d;
}

AssetPack AssetPack::load(const std::string &directory, AreaId id, bool graphics, std::uint32_t textureBudget)
{
    auto data = loadResource(directory,areaName(id),graphics,textureBudget);
    data.area = id;
    data.campaignArea.clear();
    return data;
}

AssetPack AssetPack::loadResource(const std::string &directory, const std::string &resource,
                                  bool graphics, std::uint32_t textureBudget, const AvatarSelection &avatar)
{
    require(avatar.directory.empty()==avatar.resource.empty(),"INCOMPLETE AVATAR SELECTION");
    require(world::resourceName(resource),"INVALID AREA NAME");
    const std::string base = directory + "/" + resource;
    File archive(base + ".dav");
    // Validate the complete disk header before constructing the pack.
    // A short read must never combine file data with format defaults.
    std::array<std::uint8_t,sizeof(Header)> bytes;
    archive.read(bytes.data(),bytes.size());
    Header h;
    std::memcpy(&h,bytes.data(),sizeof(h));
    checkHeader(h,archive.size);
    AssetPack data(resource,h,archive.size);
    File world(base + ".bin");
    require(world.size == h.collisionBytes, "COLLISION SIZE MISMATCH");
    world.read(data.collision, world.size);
    require(crc32(data.collision.data(), world.size) == h.collisionCrc32, "COLLISION CHECK FAILED");
    std::unique_ptr<AssetPack> chosen;
    std::vector<AssetPack> travelling;
    require((avatar.companions.empty() && avatar.encounters.empty()) ||
            (graphics && avatar.companions.size()<PartyRoster::capacity &&
             avatar.encounters.size()<=ScenePopulation::capacity &&
             !hasPartyMember(h.version) && h.bones),"UNSUPPORTED ACTOR SELECTION");
    unsigned reserveVertices = h.vertices, reserveIndices = h.indices;
    const auto preview = [&](const auto &selection) {
        require(!selection.directory.empty() && world::resourceName(selection.resource),
                "MISSING CHARACTER SELECTION");
        auto character = loadResource(selection.directory,selection.resource,graphics);
        const auto &a = character.header;
        require(a.version==areaVersion && a.frames==h.frames && a.bones && a.skins==a.vertices &&
                a.instances==a.meshes && !a.rooms,"INCOMPATIBLE AVATAR");
        reserveVertices += a.vertices;
        reserveIndices += a.indices;
        return character;
    };
    if (!avatar.resource.empty()) {
        require(!hasPartyMember(h.version) && h.bones && world::resourceName(avatar.resource),
                "AVATAR REQUIRES A SOLO START");
        chosen = std::make_unique<AssetPack>(preview(avatar));
        const auto &a = chosen->header;
        data.header.height = a.height;
        data.header.radius = a.radius;
        data.header.fps = a.fps;
    }
    if (!graphics) return data;
    travelling.reserve(avatar.companions.size());
    for (const auto &guest : avatar.companions) {
        require(guest.resource.size()>3 && guest.resource.compare(0,3,"ta_")==0,
                "INVALID TRAVELLING ACTOR");
        for (const auto &old : travelling)
            require(old.campaignArea!=guest.resource,"DUPLICATE TRAVELLING ACTOR");
        travelling.push_back(preview(guest));
    }
    struct Encounter {
        AssetPack pack;
        std::vector<const EncounterSelection *> placements;
    };
    std::vector<Encounter> staged;
    staged.reserve(avatar.encounters.size());
    for (const auto &placement : avatar.encounters) {
        const auto &guest = placement.character;
        const auto local = placedActorResource(resource,guest.sourceRecord);
        require(guest.resource.size()>3 && (guest.resource.compare(0,3,"ta_")==0 || guest.resource==local) &&
                guest.sourceRecord!=world::unknown && valid(placement.feet) && coord(placement.yaw),
                "INVALID ENCOUNTER ACTOR");
        if (std::any_of(travelling.begin(),travelling.end(),[&](const auto &other) {
            return other.campaignArea==guest.resource;
        })) continue;
        for (const auto &other : staged) for (const auto *p : other.placements)
            require(p->character.sourceRecord!=guest.sourceRecord &&
                    p->character.resource!=guest.resource,"DUPLICATE ENCOUNTER ACTOR");
        auto actor = preview(guest);
        const auto match = std::find_if(staged.begin(),staged.end(),[&](const auto &other) {
            const auto &original = *other.placements.front();
            return !placement.sourceTemplate.empty() && original.prone==placement.prone &&
                   world::equal(original.sourceTemplate,placement.sourceTemplate) &&
                   sameCharacter(other.pack,actor);
        });
        if (match==staged.end()) staged.push_back({std::move(actor),{&placement}});
        else {
            reserveVertices -= actor.header.vertices;
            reserveIndices -= actor.header.indices;
            match->placements.push_back(&placement);
        }
    }
    // Avoid reallocating the complete scenery arrays when inserting bodies.
    data.vertices.reserve(reserveVertices);
    data.indices.reserve(reserveIndices);
    archive.read(data.meshes, h.meshes);
    archive.read(data.instances, h.instances);
    archive.read(data.textures, h.textures);
    archive.read(data.vertices, h.vertices);
    archive.read(data.indices, h.indices);
    if (h.indices % 2) {
        std::uint16_t pad;
        archive.read(&pad, sizeof(pad));
        require(!pad, "INVALID AREA PADDING");
    }
    archive.read(data.skins, h.skins);
    archive.read(data.palettes, h.frames * h.bones);
    archive.read(data.rooms, h.rooms);
    if (hasPartyMember(h.version)) archive.read(&data.member, sizeof(data.member));
    if (hasRoster(h.version)) archive.read(&data.roster, sizeof(data.roster));
    Population rigs{};
    if (hasPopulation(h.version)) {
        archive.read(&rigs,sizeof(rigs));
        require(rigs.count && rigs.count<=Population::capacity,"INVALID RIG COUNT");
        data.population.count = rigs.count;
        std::copy_n(rigs.residents,rigs.count,data.population.residents);
    }
    data.validateTables();
    if (std::any_of(data.meshes.begin(),data.meshes.end(),[](const Mesh &m) {
            return m.flags & (placeable|sharedResident|navigationGrid|motionSet);
        })) {
        data.placeables = dpl::Data::read(base+".dpl",data.meshes,data.instances,rigs,data.palettes);
        for (const auto &actor : data.placeables.actors) {
            auto &r = data.population.residents[data.population.count++];
            r = rigs.residents[actor.rig];
            std::copy_n(actor.feet,3,r.actor.spawn);
            r.actor.yaw = actor.yaw;
        }
        data.validateMotions();
    }
    std::vector<std::uint8_t> attached;
    if (chosen) {
        data.applyAvatar(*chosen);
        attached = std::move(chosen->texels);
        chosen.reset();
    }
    // Decide which placements will add a rig before growing any animation
    // buffers. The previous scene is still resident during a transition.
    // Growing a partly built sample vector can temporarily require both
    // its old and its doubled allocation on the Vita's small heap.
    std::size_t samples = data.placeables.motions.samples.size();
    std::size_t skins = data.skins.size();
    auto countRig = [&](const AssetPack &actor) {
        samples += actor.placeables.motions.samples.size();
        skins += actor.skins.size();
    };
    for (const auto &actor : travelling) countRig(actor);
    if (!staged.empty()) {
        using Placement = std::array<float,4>;
        std::vector<Placement> occupied;
        occupied.reserve(data.population.count+avatar.encounters.size());
        for (unsigned i=0; i<data.population.count; ++i) {
            const auto &a = data.population.residents[i].actor;
            occupied.push_back({a.spawn[0],a.spawn[1],a.spawn[2],a.yaw});
        }
        for (auto &encounter : staged) {
            auto &places = encounter.placements;
            auto next = places.begin();
            for (const auto *p : places) {
                // An existing map placement takes precedence even when
                // another instance of the same actor needs a new rig.
                const Placement point{p->feet[0],p->feet[1],p->feet[2],p->yaw};
                if (std::find(occupied.begin(),occupied.end(),point)!=occupied.end()) continue;
                occupied.push_back(point);
                *next++ = p;
            }
            places.erase(next,places.end());
            if (places.empty()) encounter.pack = {};
            else countRig(encounter.pack);
        }
    }
    require(samples<=4*dpl::byteLimit/sizeof(dpl::MotionSample),"TOO MANY ACTOR SAMPLES");
    data.placeables.motions.samples.reserve(samples);
    data.skins.reserve(skins);
    const auto attach = [&](AssetPack &actor, const TemplateActorSelection &selection,
                            const EncounterSelection *placement) {
        data.appendActor(actor,selection,placement);
        attached.insert(attached.end(),actor.texels.begin(),actor.texels.end());
        actor = {};
    };
    for (unsigned i=0; i<travelling.size(); ++i)
        attach(travelling[i],avatar.companions[i],nullptr);
    for (auto &encounter : staged) {
        unsigned rig = world::unknown;
        for (const auto *p : encounter.placements) {
            if (rig==world::unknown) {
                rig = data.rigCount();
                attach(encounter.pack,p->character,p);
                continue;
            }
            require(data.population.count<ScenePopulation::capacity &&
                    data.placeables.actors.size()<dpl::extraActors,"TOO MANY ENCOUNTER ACTORS");
            auto &row = data.population.residents[data.population.count++];
            row = data.population.residents[rig];
            std::copy_n(p->feet,3,row.actor.spawn);
            row.actor.yaw = p->yaw;
            data.meshes.at(row.actor.firstMesh).flags |= sharedResident;
            const auto source = data.encounters.back().sourceRecord;
            data.placeables.actors.push_back({p->character.sourceRecord,source,rig,unsigned(p->active),
                                              {p->feet[0],p->feet[1],p->feet[2]},p->yaw});
        }
    }
    if (!attached.empty()) {
        // Logical bytes of the composed pack. Streaming still uses the
        // physical archive offset and only reads textures from this area.
        data.fileSize = std::uint32_t(packedBytes(data.header));
        data.validateTables();
        data.validateMotions();
    }
    if (textureBudget) {
        data.streamed = texture_cache::prepare(base+".dav",archive.size-h.textureBytes,data.header,
                                                data.textures,textureBudget,attached);
        require(bool(data.streamed),"TEXTURE POOL EMPTY");
    } else {
        data.texels.reserve(data.header.textureBytes);
        archive.read(data.texels, h.textureBytes);
        data.texels.insert(data.texels.end(),attached.begin(),attached.end());
    }
    return data;
}

void AssetPack::arrive(Vec3 feet, float yaw)
{
    waypointArrival = true;
    const auto old = header;
    header.spawn[0] = feet.x;
    header.spawn[1] = feet.y;
    header.spawn[2] = feet.z;
    header.yaw = yaw;
    if (hasCompanion()) placeFollower(header,old.spawn[0],old.spawn[1],old.yaw,member);
    for (unsigned slot=2; slot<partySize(); ++slot)
        placeFollower(header,old.spawn[0],old.spawn[1],old.yaw,roster.extra[slot-2]);
}

AssetPack::BoneRange AssetPack::bonesFor(unsigned mesh) const
{
    unsigned first = 0;
    for (unsigned slot=2; slot<partySize(); ++slot) {
        const auto &a = follower(slot);
        if (mesh < a.firstMesh) return {first, a.firstBone-first};
        first = a.firstBone;
    }
    for (unsigned i = 0; i < rigCount(); ++i) {
        const auto &a = population.residents[i].actor;
        if (mesh < a.firstMesh) return {first, a.firstBone-first};
        first = a.firstBone;
    }
    return {first,header.bones-first};
}

void AssetPack::validate() const
{
    validateTables();
    validateMotions();
    require(streamed ? (texels.empty() && streamed.originals.size() == header.textures &&
                        streamed.tails.size() == header.textures && streamed.textureBytes == header.textureBytes)
                     : texels.size() == header.textureBytes, "INCOMPLETE TEXTURES");
}

void AssetPack::validateMotions() const
{
    const auto &motions = placeables.motions;
    const auto leader = std::find_if(meshes.begin(),meshes.end(),[](const Mesh &m) { return m.flags&player; });
    const auto trackBones = [&](unsigned first) -> unsigned {
        if (first==unsigned(leader-meshes.begin())) return hasCompanion() ? member.firstBone : partyBones();
        if (hasCompanion() && first==member.firstMesh) return partyBones()-member.firstBone;
        for (unsigned slot=2; slot<partySize(); ++slot)
            if (first==follower(slot).firstMesh) return bonesFor(first).count;
        for (unsigned i=0; i<rigCount(); ++i) {
            const auto mesh = population.residents[i].actor.firstMesh;
            if (mesh==first) return bonesFor(mesh).count;
        }
        return 0;
    };
    const auto validName = [](const auto &s) {
        return std::memchr(s,0,sizeof(s)) && dpl::motionName(s);
    };
    // A weapon switch needs both an attached model and an authored
    // attack in each set. Never bind either to a neighbouring actor.
    struct Loadout {
        unsigned parts = 0;
        bool attacks[2]{};
    };
    std::vector<Loadout> equipment;
    if (std::any_of(meshes.begin(),meshes.end(),[](const auto &m){ return m.flags&weaponMeshes; })) {
        equipment.resize(meshes.size());
        unsigned first = ~0u;
        for (unsigned i=0; i<meshes.size(); ++i) {
            const auto flags = meshes[i].flags;
            if (!(flags&player)) continue;
            if (trackBones(i)) first = i;
            if (!(flags&weaponMeshes)) continue;
            require(first<i && (meshes[first].flags&motionSet),"WEAPON WITHOUT A BODY");
            equipment[first].parts |= flags&weaponMeshes;
        }
    }
    unsigned next = 0, nextEvent = 0;
    std::ptrdiff_t sets = 0;
    for (const auto &track : motions.tracks) {
        require(track.firstMesh<meshes.size() && (meshes[track.firstMesh].flags&motionSet) &&
                track.bones && track.bones<=256 && track.bones==trackBones(track.firstMesh) &&
                track.frames>=2 && track.frames<=451 && track.seconds>0 && track.seconds<15 &&
                track.kind()<=Motion::hit && validName(track.node) && validName(track.resource) &&
                track.linearScale>0 && track.linearScale<=1 && track.translationScale>0 &&
                track.translationScale<=32 && track.firstSample==next &&
                track.firstEvent==nextEvent && track.events<=motions.events.size()-nextEvent &&
                range(next,track.bones*track.frames,unsigned(motions.samples.size())),"INVALID MOTION TRACK");
        require(track.partner()==~0u || (track.kind()==Motion::named && track.animationRow!=~0u),
                "INVALID MOTION PARTNER");
        if (track.weapon()!=WeaponTrack::common) {
            require(track.weapon()<=WeaponTrack::alternate && !equipment.empty() &&
                    equipment[track.firstMesh].parts==weaponMeshes,"MISSING OR INVALID WEAPON SET");
            if (track.kind()==Motion::attack)
                equipment[track.firstMesh].attacks[track.weapon()==WeaponTrack::alternate] = true;
        }
        next += track.bones*track.frames;
        for (unsigned i=0; i<track.events; ++i) {
            const auto &event = motions.events[nextEvent++];
            require(event.validTime(track.seconds) &&
                    std::memchr(event.text,0,sizeof(event.text)),"INVALID MOTION EVENT");
        }
        bool first = true;
        for (const auto &old : motions.tracks) {
            if (&old==&track) break;
            if (old.firstMesh!=track.firstMesh) continue;
            first = false;
            if (old.weapon()!=track.weapon() || old.partner()!=track.partner()) continue;
            require((track.kind()==Motion::named || old.kind()!=track.kind()) &&
                    (track.animationRow==~0u || old.animationRow!=track.animationRow) &&
                    !world::equal(old.node,track.node),"AMBIGUOUS MOTION TRACK");
        }
        sets += first;
    }
    for (const auto &set : equipment)
        require(!set.parts || (set.parts==weaponMeshes && set.attacks[0] && set.attacks[1]),
                "INCOMPLETE WEAPON SET");
    require(next==motions.samples.size() && nextEvent==motions.events.size() &&
            std::count_if(meshes.begin(),meshes.end(),[](const Mesh &m) {
                return (m.flags&motionSet)!=0;
            })==sets,"UNBOUND MOTION SET");
}

void AssetPack::validateTables() const
{
    const auto &h = header;
    checkHeader(h, fileSize);
    require(meshes.size() == h.meshes && instances.size() == h.instances && textures.size() == h.textures &&
            vertices.size() == h.vertices && indices.size() == h.indices && skins.size() == h.skins &&
            palettes.size() == h.bones * h.frames && rooms.size() == h.rooms, "INCOMPLETE AREA");
    require(hasRoster(h.version) ? roster.valid() : !roster.count, "INVALID PARTY ROSTER");
    if (hasCompanion()) {
        require(member.firstMesh && member.firstMesh < h.meshes &&
                member.firstBone && member.firstBone < h.bones && h.frames > 1 &&
                valid(member.spawn) && coord(member.yaw) && member.height > 0 && member.height <= 6 &&
                member.radius > 0 && member.radius <= 3, "INVALID PARTY MEMBER");
    }
    const bool populated = hasPopulation(h.version);
    require(population.count<=ScenePopulation::capacity && placeables.actors.size()<=population.count &&
            arrivals.size()+encounters.size()<=rigCount() && areaRigs()<=Population::capacity &&
            arrivalPartySize()<=PartyRoster::capacity && (rigCount()>0)==populated,
            "INVALID RESIDENT COUNT");
    unsigned lastMesh = hasCompanion() ? member.firstMesh : 0, lastBone = 0;
    for (unsigned slot=2; slot<partySize(); ++slot) {
        const auto &a = follower(slot);
        require(a.firstMesh>lastMesh && a.firstMesh<h.meshes && a.firstBone>lastBone &&
                a.firstBone<h.bones && a.firstBone-lastBone<=256 &&
                valid(a.spawn) && coord(a.yaw) && a.height>0 && a.height<=6 &&
                a.radius>0 && a.radius<=3, "INVALID EXTRA COMPANION");
        lastMesh = a.firstMesh;
        lastBone = a.firstBone;
    }
    if (hasCompanion()) require(partyBones()>member.firstBone, "OVERLAPPING PARTY ARMATURES");
    if (populated) {
        for (unsigned i = 0; i < rigCount(); ++i) {
            const auto &r = population.residents[i];
            const auto &a = r.actor;
            require(a.firstMesh > lastMesh && a.firstMesh < h.meshes &&
                    a.firstBone > lastBone && a.firstBone < h.bones && a.firstBone-lastBone <= 256 &&
                    valid(a.spawn) && coord(a.yaw) && a.height > 0 && a.height <= 6 &&
                    a.radius > 0 && a.radius <= 3 && r.seconds >= .1f && r.seconds <= 120 &&
                    h.frames > 1, "INVALID RESIDENT");
            lastMesh = a.firstMesh;
            lastBone = a.firstBone;
        }
    }
    require(h.bones-lastBone <= 256,"ACTOR ARMATURE TOO LARGE");
    const auto firstGuest = hasCompanion() ? member.firstMesh :
                            populated ? population.residents[0].actor.firstMesh : h.meshes;
    const std::uint32_t validRooms = h.rooms == 32 ? ~0u : (1u << h.rooms) - 1;
    for (unsigned i = 0; i < rooms.size(); ++i) {
        const auto mask = rooms[i].visibleMask;
        require((mask & (1u << i)) && !(mask & ~validRooms), "INVALID ROOM VISIBILITY");
        for (unsigned j = 0; j < i; ++j)
            require(rooms[i].id != rooms[j].id, "DUPLICATE ROOM ID");
    }
    for (unsigned mesh = 0; mesh < h.meshes; ++mesh) {
        const auto &m = meshes[mesh];
        require(m.texture < h.textures &&
                !(m.flags & ~(cutout | player | billboard | unlit | twoSided | placeable | sharedResident |
                              navigationGrid | motionSet | bodyLod2 | bodyLod3 | weaponMeshes)) &&
                (!(m.flags & weaponMeshes) || ((m.flags & player) && m.firstSkin!=noSkin &&
                    (m.flags & weaponMeshes)!=weaponMeshes)) &&
                (!(m.flags & (bodyLod2|bodyLod3)) ||
                    ((m.flags & player) && (m.flags & (bodyLod2|bodyLod3))!=(bodyLod2|bodyLod3))) &&
                (!(m.flags & motionSet) || ((m.flags & player) && m.firstSkin!=noSkin)) &&
                (!(m.flags & (sharedResident|navigationGrid)) || (populated && (m.flags & player))) &&
                (!(m.flags & placeable) || !(m.flags & (player | billboard))) &&
                range(m.firstVertex, m.vertexCount, h.vertices) && m.vertexCount <= 64000 &&
                range(m.firstIndex, m.indexCount, h.indices) && !(m.indexCount % 3), "INVALID MESH");
        require(m.firstSkin == noSkin || ((m.flags & player) && range(m.firstSkin, m.vertexCount, h.skins)),
                "INVALID SKIN RANGE");
        if (hasCompanion() || populated || hasRoster(h.version)) {
            const bool guest = mesh >= firstGuest;
            if (guest) require((m.flags & player) && !(m.flags & billboard) && m.firstSkin != noSkin,
                               "INVALID PARTY MESH");
            const auto bones = bonesFor(mesh);
            if (m.firstSkin != noSkin)
                for (unsigned v = 0; v < m.vertexCount; ++v) {
                    const auto &s = skins[m.firstSkin + v];
                    for (unsigned j = 0; j < 4; ++j) {
                        if (!s.weight[j]) continue;
                        require(s.bone[j] < bones.count, "INVALID LOCAL BONE");
                        if (hasCompanion() && !bones.first)
                            require((s.bone[j] >= member.firstBone) == guest, "CROSSED ARMATURES");
                    }
                }
        }
        for (std::size_t i = m.firstIndex; i < m.firstIndex + m.indexCount; ++i)
            require(indices[i] < m.vertexCount, "INVALID MESH INDEX");
    }
    for (const auto &i : instances)
        require(i.mesh < meshes.size() && valid(i.model) && valid(i.center) &&
                !(i.roomMask & ~validRooms) && coord(i.radius) && i.radius >= 0 && coord(i.nearDistance) &&
                coord(i.farDistance) && i.farDistance >= i.nearDistance, "INVALID INSTANCE");
    if (hasCompanion() || populated || hasRoster(h.version)) {
        std::vector<bool> placed(meshes.size());
        bool leader = false;
        for (const auto &obj : instances) {
            if (!(meshes[obj.mesh].flags & player)) continue;
            require(!placed[obj.mesh] && !obj.roomMask, "INVALID PARTY INSTANCE");
            placed[obj.mesh] = true;
            if (obj.mesh < firstGuest) leader = true;
        }
        require(leader && std::all_of(placed.begin()+firstGuest,placed.end(),[](bool p) { return p; }),
                "INCOMPLETE PARTY");
    }
    for (const auto &v : vertices)
        require(coord(v.x) && coord(v.y) && coord(v.z) && (v.u & 0x7c00) != 0x7c00 &&
                (v.v & 0x7c00) != 0x7c00, "INVALID VERTEX");
    for (const auto &t : textures) {
        const auto legal = [](unsigned n) { return n && n <= 2048 && !(n & (n - 1)); };
        require(legal(t.width) && legal(t.height) && t.levels && t.levels <= 12 &&
                (t.format == rgba8 || t.format == bc1 || t.format == bc3) &&
                range(t.offset, t.bytes, h.textureBytes), "INVALID TEXTURE");
        unsigned w = t.width, y = t.height, size = 0;
        for (unsigned i = 0; i < t.levels; ++i) {
            size += t.format == rgba8 ? w * y * 4 : ((w + 3) / 4) * ((y + 3) / 4) * (t.format == bc1 ? 8 : 16);
            require(w > 1 || y > 1 || i + 1 == t.levels, "INVALID MIP COUNT");
            w = std::max(1u, w / 2);
            y = std::max(1u, y / 2);
        }
        require(size == t.bytes, "TEXTURE SIZE MISMATCH");
    }
    for (const auto &s : skins) {
        unsigned sum = 0;
        for (unsigned i = 0; i < 4; ++i) {
            require(!s.weight[i] || s.bone[i] < h.bones, "INVALID BONE");
            sum += s.weight[i];
        }
        require(sum == 255, "INVALID SKIN WEIGHTS");
    }
    for (const auto &p : palettes) require(valid(p.m), "INVALID ANIMATION");
}

Upload AssetPack::upload() const
{
    require(!vertices.empty() && (!texels.empty() || streamed), "AREA ALREADY UPLOADED");
    return {header, meshes.data(), vertices.data(), indices.data(), textures.data(), texels.data(),
            instances.data(), streamed ? &streamed : nullptr};
}

std::unique_ptr<Physics> AssetPack::makePhysics() const
{
    auto world = std::make_unique<Physics>(collision.data(), collision.size());
    const auto &s = header.spawn;
    require(world->spawn({s[0], s[1], s[2]}, header.height, header.radius), "NO STANDING ROOM AT SPAWN");
    return world;
}

void AssetPack::discardStaging()
{
    release(vertices);
    release(skins);
    release(indices);
    release(textures);
    release(texels);
    streamed = {};
    release(collision);
}
} // namespace dao::vita
