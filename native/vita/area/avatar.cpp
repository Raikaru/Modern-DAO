#include "assets.h"
#include <algorithm>
#include <stdexcept>

namespace dao::vita {
namespace {
void check(bool valid)
{
    if (!valid) throw std::runtime_error("INCOMPATIBLE AVATAR LAYOUT");
}

template<class T>
void replace(std::vector<T> &area, unsigned begin, unsigned count, const std::vector<T> &avatar)
{
    check(begin<=area.size() && count<=area.size()-begin);
    area.erase(area.begin()+begin,area.begin()+begin+count);
    area.insert(area.begin()+begin,avatar.begin(),avatar.end());
}

struct Range {
    unsigned mesh, object, vertex, index;
    unsigned meshes = 0, vertices = 0, indices = 0;
};

// The converter appends the player after scenery and interactive objects,
// followed by actor-local resident rigs. Only these layouts can be spliced.
Range playerRange(const AssetPack &scene)
{
    const auto &meshes = scene.meshes;
    const auto first = std::find_if(meshes.begin(),meshes.end(),[](const Mesh &m) {
        return m.flags&player;
    });
    check(first!=meshes.end() && first->firstSkin==0);
    const auto &objects = scene.instances;
    const auto begin = unsigned(first-meshes.begin());
    const auto end = scene.population.count ? scene.population.residents[0].actor.firstMesh :
                                             unsigned(meshes.size());
    check(begin<end && meshes.size()-begin<=objects.size());
    const auto object = unsigned(objects.size()-(meshes.size()-begin));
    Range span{begin,object,first->firstVertex,first->firstIndex};
    for (unsigned i=0; i<object; ++i) check(objects[i].mesh<begin);
    for (unsigned i=0; i<begin; ++i) {
        const auto &mesh = meshes[i];
        check(mesh.firstVertex+mesh.vertexCount<=span.vertex &&
              mesh.firstIndex+mesh.indexCount<=span.index && mesh.firstSkin==noSkin);
    }
    for (unsigned i=begin; i<meshes.size(); ++i) {
        const auto &mesh = meshes[i];
        check(objects[object+i-begin].mesh==i && !objects[object+i-begin].roomMask &&
              (mesh.flags&player) && !(mesh.flags&billboard) && mesh.firstSkin!=noSkin);
        if (i<end) {
            check(mesh.firstVertex==span.vertex+span.vertices && mesh.firstIndex==span.index+span.indices &&
                  mesh.firstSkin==span.vertices);
            ++span.meshes;
            span.vertices += mesh.vertexCount;
            span.indices += mesh.indexCount;
        } else {
            check(mesh.firstVertex>=span.vertex+span.vertices && mesh.firstIndex>=span.index+span.indices &&
                  mesh.firstSkin>=span.vertices);
        }
    }
    return span;
}

// Individual DPL files retain their original 256 tracks and 4 MiB cap.
// Loading separate campaign actors can exceed that count with many
// short clips. Bound both the combined table and its sample payload.
void checkCombinedMotions(std::uint64_t tracks, std::uint64_t samples, std::uint64_t events)
{
    const auto bytes = tracks*sizeof(dpl::MotionTrack)+samples*sizeof(dpl::MotionSample)+
                       events*sizeof(MotionEvent);
    check(tracks<=2*dpl::Motions::limit && bytes<=4*dpl::byteLimit);
}

void replaceMotions(dpl::Motions &scene, dpl::Motions &avatar, const Range &old, unsigned meshes)
{
    unsigned tracks = 0, samples = 0, events = 0;
    for (const auto &track : scene.tracks) {
        if (track.firstMesh!=old.mesh) break;
        ++tracks;
        samples += track.frames*track.bones;
        events += track.events;
    }
    checkCombinedMotions(scene.tracks.size()-tracks+avatar.tracks.size(),
                         scene.samples.size()-samples+avatar.samples.size(),
                         scene.events.size()-events+avatar.events.size());
    for (unsigned i=tracks; i<scene.tracks.size(); ++i) {
        auto &track = scene.tracks[i];
        check(track.firstMesh>=old.mesh+old.meshes);
        track.firstMesh = track.firstMesh-old.meshes+meshes;
        track.firstSample = track.firstSample-samples+unsigned(avatar.samples.size());
        track.firstEvent = track.firstEvent-events+unsigned(avatar.events.size());
    }
    for (auto &track : avatar.tracks) {
        check(!track.firstMesh);
        track.firstMesh = old.mesh;
    }
    replace(scene.tracks,0,tracks,avatar.tracks);
    replace(scene.samples,0,samples,avatar.samples);
    replace(scene.events,0,events,avatar.events);
}
} // namespace

void AssetPack::applyAvatar(AssetPack &avatar)
{
    const auto old = playerRange(*this);
    const auto body = playerRange(avatar);
    const auto &a = avatar.header;
    auto &h = header;
    check(!body.mesh && !body.vertex && !body.index && body.meshes==a.meshes &&
          body.vertices==a.vertices && body.indices==a.indices);
    const auto oldBones = partyBones();
    const unsigned bones = h.bones-oldBones+a.bones;
    check(bones<=(hasPopulation(h.version) ? 2048u : 256u));
    std::vector<Palette> poses;
    poses.reserve(bones*h.frames);
    for (unsigned frame=0; frame<h.frames; ++frame) {
        const auto hero = avatar.palettes.begin()+frame*a.bones;
        const auto actors = palettes.begin()+frame*h.bones;
        poses.insert(poses.end(),hero,hero+a.bones);
        poses.insert(poses.end(),actors+oldBones,actors+h.bones);
    }
    palettes = std::move(poses);
    h.bones = bones;

    // Preserve every resident and shared actor, including inactive ones.
    for (unsigned i=0; i<population.count; ++i) {
        auto &rig = population.residents[i].actor;
        rig.firstBone = rig.firstBone-oldBones+a.bones;
        rig.firstMesh = rig.firstMesh-old.meshes+a.meshes;
    }
    replaceMotions(placeables.motions,avatar.placeables.motions,old,a.meshes);
    for (unsigned i=old.mesh+old.meshes; i<meshes.size(); ++i) {
        auto &mesh = meshes[i];
        mesh.firstVertex = mesh.firstVertex-old.vertices+a.vertices;
        mesh.firstSkin = mesh.firstSkin-old.vertices+a.vertices;
        mesh.firstIndex = mesh.firstIndex-old.indices+a.indices;
    }
    for (unsigned i=old.object+old.meshes; i<instances.size(); ++i)
        instances[i].mesh = instances[i].mesh-old.meshes+a.meshes;
    for (auto &mesh : avatar.meshes) {
        mesh.firstVertex += old.vertex;
        mesh.firstIndex += old.index;
        mesh.texture += h.textures;
    }
    for (auto &instance : avatar.instances) instance.mesh += old.mesh;
    replace(meshes,old.mesh,old.meshes,avatar.meshes);
    replace(instances,old.object,old.meshes,avatar.instances);
    replace(vertices,old.vertex,old.vertices,avatar.vertices);
    replace(indices,old.index,old.indices,avatar.indices);
    replace(skins,0,old.vertices,avatar.skins);

    // Retain the disk offsets of area textures, dropping every unused
    // descriptor so the original player consumes no GPU pool space.
    for (auto t : avatar.textures) {
        t.offset += h.textureBytes;
        textures.push_back(t);
    }
    std::vector<unsigned> remap(textures.size(),~0u);
    for (const auto &mesh : meshes) remap.at(mesh.texture) = 0;
    unsigned kept = 0;
    for (unsigned i=0; i<textures.size(); ++i) {
        if (remap[i]) continue;
        remap[i] = kept;
        textures[kept++] = textures[i];
    }
    textures.resize(kept);
    for (auto &mesh : meshes) mesh.texture = remap.at(mesh.texture);
    h.meshes = unsigned(meshes.size());
    h.instances = unsigned(instances.size());
    h.vertices = unsigned(vertices.size());
    h.indices = unsigned(indices.size());
    h.skins = unsigned(skins.size());
    h.textures = kept;
    h.textureBytes += a.textureBytes;
}

void AssetPack::appendActor(AssetPack &actor, const TemplateActorSelection &selection,
                            const EncounterSelection *placement)
{
    const auto span = playerRange(actor);
    const auto &a = actor.header;
    auto &h = header;
    check(!span.mesh && !span.vertex && !span.index && span.meshes==a.meshes &&
          span.vertices==a.vertices && span.indices==a.indices &&
          population.count<ScenePopulation::capacity &&
          (placement || (encounters.empty() && arrivalPartySize()<PartyRoster::capacity)) &&
          h.bones+a.bones<=2048 && h.frames<=64 && h.textureBytes+a.textureBytes<=56u<<20);
    const unsigned rig = rigCount();
    auto &motions = placeables.motions;
    const auto &extra = actor.placeables.motions;
    checkCombinedMotions(motions.tracks.size()+extra.tracks.size(),
                         motions.samples.size()+extra.samples.size(),
                         motions.events.size()+extra.events.size());
    for (auto track : extra.tracks) {
        track.firstMesh += h.meshes;
        track.firstSample += unsigned(motions.samples.size());
        track.firstEvent += unsigned(motions.events.size());
        motions.tracks.push_back(track);
    }
    const auto append = [](auto &out, const auto &source) {
        out.insert(out.end(),source.begin(),source.end());
    };
    append(motions.samples,extra.samples);
    append(motions.events,extra.events);
    for (auto m : actor.meshes) {
        m.firstVertex += h.vertices;
        m.firstIndex += h.indices;
        m.firstSkin += h.skins;
        m.texture += h.textures;
        meshes.push_back(m);
    }
    for (auto i : actor.instances) {
        i.mesh += h.meshes;
        instances.push_back(i);
    }
    for (auto t : actor.textures) {
        t.offset += h.textureBytes;
        textures.push_back(t);
    }
    append(vertices,actor.vertices);
    append(indices,actor.indices);
    append(skins,actor.skins);
    std::vector<Palette> poses;
    poses.reserve(palettes.size()+actor.palettes.size());
    for (unsigned frame=0; frame<h.frames; ++frame) {
        const auto old = palettes.begin()+frame*h.bones;
        const auto guest = actor.palettes.begin()+frame*a.bones;
        poses.insert(poses.end(),old,old+h.bones);
        poses.insert(poses.end(),guest,guest+a.bones);
    }
    palettes = std::move(poses);
    // The incoming actor's local skin palette is independent of the
    // existing hero and NPCs. Preserve every shared placement and rig ID.
    auto *rows = population.residents;
    std::move_backward(rows+rig,rows+population.count,rows+population.count+1);
    const auto *start = placement ? placement->feet : h.spawn;
    const auto yaw = placement ? placement->yaw : h.yaw;
    rows[rig] = {{h.meshes,h.bones,{start[0],start[1],start[2]},yaw,a.height,a.radius},
                 float(h.frames-1)/a.fps};
    ++population.count;
    (placement ? encounters : arrivals).push_back({selection.resource,selection.sourceRecord});
    h.version = crowdAreaVersion;
    h.meshes += a.meshes;
    h.instances += a.instances;
    h.textures += a.textures;
    h.vertices += a.vertices;
    h.indices += a.indices;
    h.skins += a.skins;
    h.bones += a.bones;
    h.textureBytes += a.textureBytes;
}
} // namespace dao::vita
