#include "placeables.h"
#include "animation_clip.h"
#include "world.h"
#include "../campaign/tables.h"

#include <Game/ScriptConstants.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>

namespace dao::vita::convert {
namespace {
using namespace Gff4::FieldId;
using data::Gff;
using data::Installation;
using scene::require;
using glm::vec3;
using glm::vec4;
using glm::mat4;
using glm::quat;
using campaign::tables::Columns;

std::string resource(std::string name, const char *suffix)
{
    name = data::lower(name);
    if (!name.empty() && name.find('.')==std::string::npos) name += suffix;
    return name;
}

struct Appearance {
    Word type;
    std::string model, tree, states;
};
struct Catalog {
    std::map<Word,Appearance> appearances;
    std::map<Word,std::string> animations;

    explicit Catalog(const Installation &game)
    {
        const auto names = campaign::tables::worksheets(game);
        campaign::tables::rows(game,names.at(0x5d),[&](Word id, Gff::Record r, const Columns &c) {
            appearances[id] = {r.number(c.at(0x5010edc3)),data::lower(r.text(c.at(0xfd8403d5))),
                               resource(r.text(c.at(0x70f463fa)),".anb"),
                               resource(r.text(c.at(0x9a320a51)),".gda")};
        });
        campaign::tables::rows(game,names.at(0),[&](Word id, Gff::Record r, const Columns &c) {
            animations[id] = data::lower(r.text(c.at(0x7a398af9)));
        });
    }
};

dpl::Transform transform(const mat4 &matrix)
{
    const float scale = glm::length(vec3(matrix[0]));
    require(scale>0 && scale<=100 && scene::finite(vec3(matrix[3])),"Invalid placeable transform");
    const auto q = glm::normalize(glm::quat_cast(glm::mat3(matrix)/scale));
    require(std::isfinite(glm::dot(q,q)),"Invalid placeable orientation");
    return {{matrix[3].x,matrix[3].y,matrix[3].z},{q.x,q.y,q.z,q.w},scale};
}

struct Node {
    Word parent;
    std::string name;
    vec3 position{};
    quat rotation{1,0,0,0};
    float scale = 1;
};

// A rigid animated mesh can itself have children. Keep the hierarchy so a
// handle follows the hinge and a portcullis can move by pure translation.
struct Rig {
    std::vector<Node> nodes;
    std::map<std::string,Word> meshes;
    std::vector<Word> points;
    void visit(Gff::Record row, Word parent = data::nullRef, unsigned depth = 0)
    {
        require(depth<64 && nodes.size()<4096,"Invalid placeable hierarchy");
        if (!row.has(MMHChildren)) return;
        const auto list = row.children(MMHChildren);
        if (row.tag()=="node" || row.tag()=="mshh" || row.tag()=="usrp") {
            Node n{parent,data::lower(row.text(MMHName))};
            for (auto c : list) {
                if (c.tag()=="trsl") n.position = c.get<vec3>(MMHTranslation);
                if (c.tag()=="rota") n.rotation = c.get<quat>(MMHRotation);
                if (c.tag()=="scal") n.scale = c.get<float>(MMHScale);
            }
            parent = Word(nodes.size());
            nodes.push_back(n);
            if (row.tag()=="usrp") points.push_back(parent);
            if (row.tag()=="mshh")
                require(meshes.emplace(row.text(MMHID),parent).second,"Duplicate placeable mesh ID");
        }
        for (auto c : list)
            if (c.tag()=="node" || c.tag()=="mshh" || c.tag()=="usrp") visit(c,parent,depth+1);
    }

    std::vector<mat4> pose(const animation::Clip *clip, Word time) const
    {
        std::vector<mat4> result;
        result.reserve(nodes.size());
        for (const auto &n : nodes) {
            auto position = n.position;
            auto rotation = n.rotation;
            if (clip) {
                position += clip->sample(n.name+"_translation",time).position;
                rotation = clip->sample(n.name+"_rotation",time,{0,{},rotation}).orientation;
            }
            const auto parent = n.parent==data::nullRef ? mat4(1) : result.at(n.parent);
            result.push_back(parent*scene::placement(position,rotation,n.scale));
        }
        return result;
    }
};

// The physics tree names the owning MMH node and stores the shape in
// that node's local frame. The box dimensions are already half extents.
void doorBoxes(const Gff &file, Gff::Record row, const Rig &rig, const std::vector<mat4> &pose,
               const mat4 &parent, std::vector<dpl::Box> &boxes, unsigned depth = 0)
{
    require(depth<64 && boxes.size()<=64,"Invalid door collider tree");
    auto owner = parent;
    if (row.tag()=="node" || row.tag()=="mshh") {
        const auto key = data::lower(row.text(MMHName));
        const auto it = std::find_if(rig.nodes.begin(),rig.nodes.end(),[&](const Node &n){ return n.name==key; });
        require(it!=rig.nodes.end(),"Unknown physics node");
        owner = pose.at(it-rig.nodes.begin());
    }
    if (row.tag()=="shap") {
        if (!row.number(MMHShapeCollisionMaskPlaceables)) return;
        require(row.number(MMHShapeType)==2 && row.kind(MMHShapeTypeStruct)==0x2000ffffu,
                "Unsupported door shape");
        const auto ref = row.get<std::array<Word,2>>(MMHShapeTypeStruct);
        require((ref[0]>>16)==0x4000,"Invalid physics shape reference");
        const Gff::Record shape(file,ref[0]&65535,ref[1]);
        const auto h = shape.get<vec3>(MMHShapeBoxDim);
        require(scene::finite(h) && h.x>0 && h.y>0 && h.z>0,"Invalid door dimensions");
        const auto placement = scene::placement(row.get<vec3>(MMHShapePosition),row.get<quat>(MMHShapeRotation));
        // PHYLoader's placeable and non-walkable flags plus the metadata bit.
        Word mask = 0x80000004u;
        if (row.number(MMHShapeCollisionMaskNonwalkable)) mask |= 0x01000000u;
        boxes.push_back({transform(owner*placement),{h.x,h.y,h.z},mask});
    }
    if (row.has(MMHChildren))
        for (auto child : row.children(MMHChildren)) doorBoxes(file,child,rig,pose,owner,boxes,depth+1);
}

struct PreparedModel {
    scene::Model parts;
    gfx::Geometry geometry;
    Rig rig;
    std::vector<dpl::Point> points;
    std::vector<dpl::Box> boxes;
    std::vector<dpl::Track> tracks;
    std::vector<dpl::Transform> samples;
    Word states = 0;
    float radius = 0;

    dpl::Track bake(const animation::Clip *clip, bool resting)
    {
        const unsigned intervals = resting ? 0 : std::max(1u,Word(std::lround(clip->duration*30)));
        dpl::Track t{Word(samples.size()),intervals+1,0,resting ? 0.f : clip->duration};
        require((samples.size()+t.frames*parts.size())*sizeof(dpl::Transform)<=dpl::byteLimit,
                "Oversized placeable animation");
        for (Word j=0; j<=intervals; ++j) {
            const auto time = intervals ? Word(std::lround(65535.*j/intervals)) : 0;
            const auto pose = rig.pose(clip,time);
            for (const auto &part : parts) {
                const auto &world = pose.at(rig.meshes.at(part.id));
                const auto sample = transform(world);
                // The bound contains every intermediate orientation too.
                radius = std::max(radius,glm::length(vec3(world[3]))+
                    sample.scale*(glm::length(vec3(part.bounds))+part.bounds.w));
                samples.push_back(sample);
            }
        }
        return t;
    }

    PreparedModel(const Installation &game, const Catalog &catalog, const Appearance &info)
    {
        std::tie(parts,geometry) = scene::Builder::readModel(game,info.model);
        require(!parts.empty() && parts.size()<=64,"Empty or oversized model");
        for (const auto &part : parts)
            require(part.draw.count<=maxMeshVertices,"Oversized placeable part");
        const Gff hierarchy(game.read(info.model+".mmh"),"MMH ");
        rig.visit(hierarchy.root());
        const auto bind = rig.pose(nullptr,0);
        for (const auto node : rig.points) {
            const auto &p = bind.at(node)[3];
            points.push_back({p.x,p.y,p.z});
        }
        const Gff state(game.read(info.states),"G2DA");
        const auto rows = state.root().children(G2DARowList);
        states = Word(rows.size());
        require(states && states<=32,"Invalid placeable state count");
        Word field = G2DAColumn1, block = 0;
        for (auto col : state.root().children(G2DAColumnList)) {
            if (col.number(G2DAColumnHash)==0x86a27132) block = field;
            ++field;
        }
        require(block>=G2DAColumn1+2+states,"Missing BlockVis");
        std::map<std::string,std::string> clips;
        if (!info.tree.empty()) {
            const Gff tree(game.read(info.tree),"ANBT");
            for (auto entry : tree.root().children(AnimationTree)) {
                auto name = resource(entry.text(AnimationTreeNodeFile),".ani");
                if (!name.empty()) clips[data::lower(entry.text(AnimationTreeNodeName))] = name;
            }
        }
        std::map<std::pair<std::string,bool>,dpl::Track> cached;
        for (Word from=0; from<states; ++from) for (Word to=0; to<states; ++to) {
            auto &track = tracks.emplace_back();
            const bool resting = from==to;
            const auto id = rows[from].number(G2DAColumn1+2+to);
            // A direct link to the destination's static pose needs no transition.
            if (!resting && (!id || id==rows[to].number(G2DAColumn1+2+to))) continue;
            std::string clip;
            if (id && !clips.empty()) clip = clips.at(catalog.animations.at(id));
            if (!resting && clip.empty()) continue;
            auto [it,fresh] = cached.try_emplace(std::make_pair(clip,resting));
            if (fresh) {
                if (clip.empty()) it->second = bake(nullptr,true);
                else {
                    const animation::Clip c(game.read(clip),false);
                    it->second = bake(&c,resting);
                }
            }
            track = it->second;
            if (resting) track.blocks = rows[from].number(block)!=0;
        }
        const auto file = info.model+".phy";
        if (game.contains(file)) {
            const Gff phy(game.read(file),"PHY ");
            doorBoxes(phy,phy.root(),rig,bind,mat4(1),boxes);
        }
    }
};

struct BoundModel {
    Word index;
    std::vector<Word> meshes;
    float radius;
};

BoundModel append(Pack &pack, Word appearance, const PreparedModel &model, Word limit)
{
    auto &d = pack.placeables;
    BoundModel result{Word(d.models.size()),{},model.radius};
    d.models.push_back({appearance,Word(model.parts.size()),model.states,Word(d.tracks.size()),
                        Word(d.points.size()),Word(model.points.size()),Word(d.boxes.size()),Word(model.boxes.size())});
    for (auto track : model.tracks) {
        track.firstSample += Word(d.samples.size());
        d.tracks.push_back(track);
    }
    d.samples.insert(d.samples.end(),model.samples.begin(),model.samples.end());
    d.points.insert(d.points.end(),model.points.begin(),model.points.end());
    d.boxes.insert(d.boxes.end(),model.boxes.begin(),model.boxes.end());
    std::vector<Word> local(model.geometry.vertices.size(),data::nullRef);
    std::map<Word,std::pair<Word,bool>> textures;
    for (const auto &part : model.parts) {
        const auto &draw = part.draw;
        auto [it,fresh] = textures.try_emplace(draw.texture);
        if (fresh) {
            const auto &image = model.geometry.textures.at(draw.texture);
            const bool alpha = cutoutTexture(image);
            it->second = {pack.texture(image,limit,alpha),alpha};
        }
        const auto [texture,alpha] = it->second;
        Word flags = placeable;
        if (alpha) flags |= cutout;
        if (draw.cull==gfx::Cull::none) flags |= twoSided;
        result.meshes.push_back(Word(pack.meshes.size()));
        pack.geometry(model.geometry,draw.first,draw.count,texture,flags,local);
    }
    return result;
}

void link(Pack &pack, const world::Object &o, const BoundModel &binding)
{
    auto &d = pack.placeables;
    const auto &m = d.models.at(binding.index);
    require(o.state<m.states,"Placeable state outside its table");
    const auto &rest = d.track(m,o.state,o.state);
    d.objects.push_back({o.record,binding.index,Word(pack.instances.size()),o.active,o.state,
                         {o.feet.x,o.feet.y,o.feet.z},o.yaw,binding.radius});
    const auto root = scene::placement({o.feet.x,o.feet.y,o.feet.z},glm::angleAxis(-o.yaw,vec3(0,0,1)));
    for (unsigned j=0; j<m.parts; ++j) {
        const auto &s = d.samples[rest.firstSample+j];
        const auto model = root*scene::placement(glm::make_vec3(s.translation),glm::make_quat(s.rotation),s.scale);
        Instance instance{};
        instance.mesh = binding.meshes.at(j);
        std::copy_n(glm::value_ptr(model),16,instance.model);
        std::copy_n(d.objects.back().feet,3,instance.center);
        instance.radius = binding.radius;
        pack.instances.push_back(instance);
    }
}
} // namespace

void addPlaceables(Pack &pack, const Installation &game, const std::string &resource, Word maxSize)
{
    ImportCounts counts;
    const auto area = importArea(game,resource,counts);
    const Catalog catalog(game);
    std::vector<const world::Object *> objects;
    for (const auto &o : area.objects) {
        if (o.type!=world::Type::placeable) continue;
        const auto it = catalog.appearances.find(o.appearance);
        if (it!=catalog.appearances.end() && it->second.type==ScriptConst::PLACEABLE_TYPE_DOOR)
            objects.push_back(&o);
    }
    std::sort(objects.begin(),objects.end(),[](auto a, auto b){ return a->record<b->record; });
    std::map<Word,BoundModel> cache;
    std::set<Word> skipped;
    for (const auto *o : objects) {
        const auto id = o->appearance;
        if (skipped.count(id)) continue;
        auto it = cache.find(id);
        if (it==cache.end()) {
            std::unique_ptr<PreparedModel> model;
            try {
                model = std::make_unique<PreparedModel>(game,catalog,catalog.appearances.at(id));
            } catch (const std::runtime_error &error) {
                std::printf("skipped_placeable_model=%u reason=%s\n",id,error.what());
            } catch (const std::out_of_range &) {
                std::printf("skipped_placeable_model=%u reason=missing-node-or-clip\n",id);
            }
            if (!model) { skipped.insert(id); continue; }
            it = cache.emplace(id,append(pack,id,*model,maxSize)).first;
        }
        link(pack,*o,it->second);
    }
    const auto &d = pack.placeables;
    std::printf("doors=%zu authored=%zu models=%zu points=%zu boxes=%zu samples=%zu\n",
                d.objects.size(),objects.size(),d.models.size(),d.points.size(),d.boxes.size(),d.samples.size());
}
} // namespace dao::vita::convert
