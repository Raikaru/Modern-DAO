#include "character.h"

#include "scene/internal.h"
#include <expat.h>
#include <glm/gtc/packing.hpp>
#include <memory>

namespace dao::vita::convert {
namespace {
using namespace Gff4::FieldId;
using data::Gff;
using data::View;
using scene::require;
using glm::vec2;
using glm::vec3;
using glm::vec4;
using glm::mat4;
using glm::quat;

} // namespace

// The game omits the largest component. Reconstruct it with a positive
// sign before interpolating rotations. Walking uses three 10-bit fields,
// while the 64-bit idle stores 21, 21 and 20 bits respectively.
quat decodeRotation(std::uint64_t packed, unsigned width)
{
    require(width==32 || width==64,"Unsupported rotation width");
    float q[4]{};
    const unsigned missing = unsigned(packed & 3);
    float remaining = 1;
    unsigned shift = width;
    for (unsigned i = 0; i < 4; ++i) if (i != missing) {
        const unsigned bits = width==32 ? 10 : shift==22 ? 20 : 21;
        const Word mask = (1u<<bits)-1;
        shift -= bits;
        q[i] = (float((packed >> shift) & mask) - .5f*mask) * (std::sqrt(2.f)/mask);
        remaining -= q[i]*q[i];
    }
    q[missing] = std::sqrt(std::max(0.f,remaining));
    return glm::normalize(quat(q[3],q[0],q[1],q[2]));
}

namespace {
struct Key {
    Word time;
    vec3 position{};
    quat orientation{1,0,0,0};
};
struct Clip {
    float duration;
    std::map<std::string,std::vector<Key>> tracks;

    explicit Clip(Bytes bytes)
    {
        Gff file(std::move(bytes),"ANI ");
        duration = file.root().get<float>(AnimationAnimLength);
        require(duration > 0 && duration < 15,"Unsupported movement clip length");
        for (auto node : file.root().children(AnimationNodeList)) {
            const auto target = node.number(AnimationTarget);
            if (target != 2 && target != 4 && target != 6) continue;
            require(node.kind(AnimationNodeData) == 0x2000ffffu,"Expected animation data reference");
            const auto ref = node.get<std::array<Word,2>>(AnimationNodeData);
            require((ref[0]>>16) == 0x4000,"Invalid movement track reference");
            Gff::Record list(file,ref[0]&65535,ref[1]);
            auto &track = tracks[data::lower(node.text(AnimationNodeName))];
            for (auto item : list.children(AnimationNodeData)) {
                Key key{item.number(AnimationKeyTime)};
                if (target == 2) key.orientation = decodeRotation(item.number(AnimationKeyData0),32);
                else if (target == 4) {
                    require(item.kind(AnimationKeyData0)==6,"Expected a packed 64-bit quaternion");
                    key.orientation = decodeRotation(item.get<std::uint64_t>(AnimationKeyData0),64);
                }
                else key.position = {item.get<float>(AnimationKeyData0),item.get<float>(AnimationKeyData1),
                                     item.get<float>(AnimationKeyData2)};
                require(track.empty() || key.time >= track.back().time,"Unsorted movement keyframes");
                track.push_back(key);
            }
        }
        require(tracks.count("root_rotation") && tracks.count("root_translation"),"Missing animation root tracks");
    }

    Key sample(const std::string &name, Word time, Key fallback = {}) const
    {
        const auto it = tracks.find(name);
        if (it == tracks.end() || it->second.empty()) return fallback;
        const auto &keys = it->second;
        const auto right = std::lower_bound(keys.begin(),keys.end(),time,
                                            [](const Key &k, Word t){ return k.time < t; });
        if (right == keys.end()) return keys.back();
        if (right == keys.begin() || right->time == time) return *right;
        const auto &left = *(right-1);
        const float t = float(time-left.time)/(right->time-left.time);
        return {time,glm::mix(left.position,right->position,t),
                glm::slerp(left.orientation,right->orientation,t)};
    }
};

struct Bone {
    Word parent;
    std::string name;
    vec3 position{};
    quat orientation{1,0,0,0};
    float scale = 1;
    mat4 bind{1}, inverseBind{1};
};

struct Rig {
    struct MeshNode {
        Gff::Record part;
        mat4 transform;
    };
    std::vector<Bone> nodes;
    std::map<Word,Word> byBone;
    std::vector<MeshNode> parts;

    Word find(const std::string &name) const
    {
        for (Word i = 0; i < nodes.size(); ++i) if (nodes[i].name == name) return i;
        return data::nullRef;
    }

    // A reduced body rig can omit facial joints that are still animated
    // by the clip. Keep the original head hierarchy down to those joints.
    Word includeBranch(const Rig &source, Word id)
    {
        auto bone = source.nodes.at(id);
        const auto found = find(bone.name);
        if (found != data::nullRef) return found;
        require(bone.parent != data::nullRef && nodes.size()<4096,"Incompatible head skeleton");
        bone.parent = includeBranch(source,bone.parent);
        bone.bind = nodes[bone.parent].bind*scene::placement(bone.position,bone.orientation,bone.scale);
        bone.inverseBind = glm::inverse(bone.bind);
        nodes.push_back(bone);
        return Word(nodes.size()-1);
    }

    void visit(Gff::Record node, Word parent = data::nullRef, unsigned depth = 0)
    {
        require(depth < 64 && nodes.size()+parts.size() < 4096,"Invalid skeletal hierarchy");
        if (!node.has(MMHChildren)) return;
        const auto list = node.children(MMHChildren);
        if (node.tag()=="node" || node.tag()=="mshh") {
            Bone bone{parent,data::lower(node.text(MMHName))};
            for (auto child : list) {
                if (child.tag()=="trsl") bone.position = child.get<vec3>(MMHTranslation);
                if (child.tag()=="rota") bone.orientation = child.get<quat>(MMHRotation);
                if (child.tag()=="scal") bone.scale = child.get<float>(MMHScale);
            }
            const auto bind = parent == data::nullRef ? mat4(1) : nodes[parent].bind;
            bone.bind = bind * scene::placement(bone.position,bone.orientation,bone.scale);
            if (node.tag()=="mshh") {
                parts.push_back({node,bone.bind});
                return;
            }
            bone.inverseBind = glm::inverse(bone.bind);
            parent = Word(nodes.size());
            nodes.push_back(bone);
            const Word index = node.number(MMHBoneIndex);
            if (index != data::nullRef)
                require(byBone.emplace(index,parent).second,"Repeated model bone");
        }
        for (auto child : list)
            if (child.tag()=="node" || child.tag()=="mshh") visit(child,parent,depth+1);
    }

    std::vector<mat4> pose(const Clip &clip, Word time, const std::vector<Word> &palette) const
    {
        std::vector<mat4> world;
        for (const auto &bone : nodes) {
            // The controller applies GOB locomotion. The human animation's
            // Root translation is relative to each race's standing height.
            vec3 position = bone.position;
            quat orientation = bone.orientation;
            if (bone.name != "gob") {
                orientation = clip.sample(bone.name+"_rotation",time,{0,{},orientation}).orientation;
                position += clip.sample(bone.name+"_translation",time).position;
            }
            const auto parent = bone.parent == data::nullRef ? mat4(1) : world.at(bone.parent);
            world.push_back(parent * scene::placement(position,orientation,bone.scale));
        }
        std::vector<mat4> result;
        for (Word i : palette) result.push_back(world.at(i)*nodes[i].inverseBind);
        return result;
    }
};

struct Material {
    Textures maps;
    bool failed = false;
};

void XMLCALL element(void *context, const XML_Char *tag, const XML_Char **attributes)
{
    auto &material = *static_cast<Material *>(context);
    try {
        if (data::lower(tag) != "texture") return;
        std::string name, resource;
        for (auto attr = attributes; *attr; attr+=2) {
            const auto key = data::lower(attr[0]);
            if (key == "name") name = data::lower(attr[1]);
            if (key == "resname") resource = data::lower(attr[1]);
        }
        if (!name.empty() && !resource.empty()) material.maps[name] = resource;
    } catch (...) { material.failed = true; }
}

Textures material(const data::Installation &game, std::string name)
{
    if (name.find('.') == std::string::npos) name += ".mao";
    auto xml = game.read(name);
    while (!xml.empty() && !xml.back()) xml.pop_back();
    using Parser = std::unique_ptr<XML_ParserStruct,decltype(&XML_ParserFree)>;
    Parser parser(XML_ParserCreate(nullptr),XML_ParserFree);
    require(parser && xml.size() < (1<<20),"Invalid player material");
    Material texture;
    XML_SetUserData(parser.get(),&texture);
    XML_SetStartElementHandler(parser.get(),element);
    require(XML_Parse(parser.get(),reinterpret_cast<const char *>(xml.data()),int(xml.size()),true)
            == XML_STATUS_OK && !texture.failed && !texture.maps.empty(),"Missing player material texture");
    return texture.maps;
}

Word paletteIndex(std::vector<Word> &palette, Word id)
{
    const auto found = std::find(palette.begin(),palette.end(),id);
    const Word index = Word(found-palette.begin());
    if (found == palette.end()) palette.push_back(id);
    require(palette.size() <= 256,"Equipment exceeds byte bone indices");
    return index;
}

// Bones on higher-resolution head models can have different indices.
// An unanimated branch contributes exactly its animated ancestor's skin
// matrix because its bind-space transforms cancel against inverse bind.
std::vector<Word> remap(Gff::Record part, View body, const Rig &rig,
                        Rig &base, std::vector<Word> &palette,
                        bool head, const Clip &rest, const Clip &walk)
{
    require(part.kind(MMHMeshBonesUsed)==0x80000004u,"Expected a bone list");
    const size_t offset = part.get<Word>(MMHMeshBonesUsed);
    const Word count = body.word(offset);
    require(count && count <= 256,"Invalid local bone list");
    const auto table = body.sub(offset+4,count*4);
    std::vector<Word> map;
    for (Word i = 0; i < count; ++i) {
        const auto index = table.word(4*i);
        Word node = rig.byBone.at(index);
        if (head) {
            while (rig.nodes.at(node).parent!=data::nullRef) {
                const auto &name = rig.nodes[node].name;
                if (rest.tracks.count(name+"_rotation") || rest.tracks.count(name+"_translation") ||
                    walk.tracks.count(name+"_rotation") || walk.tracks.count(name+"_translation")) break;
                node = rig.nodes[node].parent;
            }
        }
        const auto &name = rig.nodes.at(node).name;
        const Word id = head ? base.includeBranch(rig,node) : base.byBone.at(index);
        require(id < base.nodes.size() && base.nodes[id].name == name,"Equipment skeleton mismatch");
        map.push_back(paletteIndex(palette,id));
    }
    return map;
}

Skin influence(View vertex, Word weights, Word indices, const std::vector<Word> &map)
{
    const vec4 w(glm::unpackHalf2x16(vertex.word(weights)),glm::unpackHalf2x16(vertex.word(weights+4)));
    const float sum = glm::dot(w,vec4(1));
    require(sum > .9f && sum < 1.1f,"Invalid blend weight sum");
    Skin result{};
    int previous = 0;
    float total = 0;
    for (int j = 0; j < 4; ++j) {
        require(w[j]>=0,"Negative blend weight");
        total += w[j];
        const int next = j==3 ? 255 : int(std::lround(total*255/sum));
        result.weight[j] = std::uint8_t(next-previous);
        if (next > previous)
            result.bone[j] = std::uint8_t(map.at(vertex.get<std::uint16_t>(indices+2*j)));
        previous = next;
    }
    return result;
}

struct Surface {
    std::vector<Word> bones;
    Word texture = 0, flags = player|twoSided;
    bool rigid = false;
    mat4 attachment{1};
};

void equipment(Pack &pack, Gff::Record mesh, Gff::Record chunk,
               const Surface &surface, const MorphNode &morph)
{
    const Word nv = chunk.number(MeshChunkVertexCount), ni = chunk.number(MeshChunkIndexCount);
    const size_t stride = chunk.number(MeshChunkVertexSize), offset = chunk.number(MeshChunkVertexOffset);
    const size_t first = chunk.number(MeshChunkStartIndex);
    const size_t indexSize = chunk.number(MeshChunkIndexFormat)==0 ? 2 : 4;
    require(nv && nv < 1000000 && ni && ni < 3000000 && stride && stride <= 1024 &&
            chunk.number(MeshChunkPrimitiveType)==0 && !chunk.number(MeshChunkBaseVertexIndex),
            "Unsupported player mesh layout");
    const auto vb = mesh.blob(MeshVertexData).sub(offset,nv*stride);
    const auto ib = mesh.blob(MeshIndexData).sub(first*indexSize,ni*indexSize);
    std::map<Word,std::pair<Word,Word>> attributes;
    for (auto decl : chunk.children(MeshChunkVertexDeclarator)) {
        if (decl.number(MeshVertexDeclaratorStream) || decl.number(MeshVertexDeclaratorUsageIndex)) continue;
        attributes[decl.number(MeshVertexDeclaratorUsage)] =
            {decl.number(MeshVertexDeclaratorDatatype),decl.number(MeshVertexDeclaratorOffset)};
    }
    auto field = [&](Word usage, Word type) {
        const auto [format,byte] = attributes.at(usage);
        require(format==type && byte<stride,"Unsupported skinned mesh attribute");
        return byte;
    };
    const bool floatPosition = attributes.at(0).first==3;
    const bool floatNormal = attributes.at(3).first==2;
    const Word p = field(0,floatPosition ? 3 : 16);
    const Word n = field(3,floatNormal ? 2 : 16);
    const Word t = field(5,15);
    const Word w = surface.rigid ? 0 : field(1,16), b = surface.rigid ? 0 : field(2,7);
    require(morph.positions.empty() || morph.positions.size()==nv,"Morph vertex count mismatch");
    gfx::Geometry geometry;
    std::vector<Skin> skin;
    for (Word i = 0; i < nv; ++i) {
        const auto v = vb.sub(stride*i,stride);
        const auto vec = [&](Word at) {
            return vec3(glm::unpackHalf2x16(v.word(at)),glm::unpackHalf2x16(v.word(at+4)).x);
        };
        vec3 pos = floatPosition ? v.get<vec3>(p) : vec(p);
        if (!morph.positions.empty()) pos = morph.positions[i];
        vec3 normal = floatNormal ? v.get<vec3>(n) : vec(n);
        if (surface.rigid) {
            pos = vec3(surface.attachment*vec4(pos,1));
            normal = vec3(surface.attachment*vec4(normal,0));
            skin.push_back({{std::uint8_t(surface.bones.at(0)),0,0,0},{255,0,0,0}});
        } else skin.push_back(influence(v,w,b,surface.bones));
        const vec2 uv = glm::unpackHalf2x16(v.word(t));
        require(scene::finite(pos) && scene::finite(normal),"Invalid player vertex");
        geometry.vertices.push_back({pos.x,pos.y,pos.z,uv.x,uv.y,normal.x,normal.y,normal.z});
    }
    for (Word i = 0; i < ni; ++i)
        geometry.indices.push_back(indexSize==2 ? ib.get<std::uint16_t>(2*i) : ib.word(4*i));
    std::vector<Word> local(nv,data::nullRef);
    pack.geometry(geometry,0,ni,surface.texture,surface.flags,local,&skin);
}

struct Bounds {
    vec3 lo{1e9f}, hi{-1e9f};
    void include(vec3 p)
    {
        require(scene::finite(p),"Invalid animated bounds");
        lo = glm::min(lo,p);
        hi = glm::max(hi,p);
    }
};

void bake(Pack &pack, Word first, const Rig &rig, const std::vector<Word> &palette,
          const Clip &rest, const Clip &loop, Word samples)
{
    auto &h = pack.header;
    const Word frames = samples ? samples : Word(std::lround(loop.duration*30));
    require(frames >= 2 && !palette.empty(),"Missing player animation");
    h.frames = 1 + frames;
    h.fps = frames / loop.duration;
    h.bones = Word(palette.size());
    std::vector<Bounds> bounds(pack.meshes.size()-first);
    for (Word frame = 0; frame < h.frames; ++frame) {
        auto pose = !frame ? rig.pose(rest,0,palette) :
                            rig.pose(loop,Word(std::lround(65535.*(frame-1)/frames)),palette);
        // Bring the lowest sole to the feet origin. Compute each draw's
        // bounds over both clips using the final quantized blend weights.
        std::vector<Bounds> current(bounds.size());
        float floor = 1.e9f;
        for (size_t i = 0; i < current.size(); ++i) {
            const auto &m = pack.meshes[first+i];
            for (Word j = 0; j < m.vertexCount; ++j) {
                const auto &v = pack.vertices.at(m.firstVertex+j);
                const auto &s = pack.skins.at(m.firstSkin+j);
                vec3 position(0);
                for (int k = 0; k < 4; ++k) if (s.weight[k])
                    position += (s.weight[k]/255.f) * vec3(pose.at(s.bone[k])*vec4(v.x,v.y,v.z,1));
                current[i].include(position);
            }
            floor = std::min(floor,current[i].lo.z);
        }
        for (size_t i = 0; i < current.size(); ++i) {
            bounds[i].include(current[i].lo - vec3(0,0,floor));
            bounds[i].include(current[i].hi - vec3(0,0,floor));
        }
        for (auto transform : pose) {
            transform[3].z -= floor;
            Palette matrix{};
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c)
                matrix.m[4*r+c] = transform[c][r];
            pack.palettes.push_back(matrix);
        }
    }
    for (size_t i = 0; i < bounds.size(); ++i) {
        const auto &b = bounds[i];
        Instance instance{};
        instance.mesh = first+Word(i);
        const mat4 identity(1);
        const auto center = (b.hi+b.lo)*.5f;
        std::copy_n(glm::value_ptr(identity),16,instance.model);
        std::copy_n(glm::value_ptr(center),3,instance.center);
        instance.radius = glm::length(b.hi-b.lo)*.5f;
        pack.instances.push_back(instance);
    }
}
} // namespace

void Pack::character(const data::Installation &game, Word lod, Word maxSize)
{
    Outfit outfit;
    // One elf equipment set independent of save-game inventory. The full
    // helmet avoids requiring custom head morphs or facial material layers.
    for (auto model : {"em_arm_lgta","em_glv_lgta","em_boo_lgta","em_hlf_s02a"}) {
        Part part;
        part.model = std::string(model)+"_"+std::to_string(lod)+".mmh";
        outfit.parts.push_back(part);
    }
    skinCharacter(*this,game,outfit,maxSize);
}

static void skin(Pack &pack, const data::Installation &game, const Outfit &outfit, Word maxSize,
                 const Clip &rest, const Clip &loop, Word samples)
{
    const Word first = Word(pack.meshes.size());
    Rig base;
    std::vector<Word> palette;
    const MorphNode unchanged;
    std::set<std::string> applied;
    for (const auto &model : outfit.parts) {
        auto bytes = game.read(model.model);
        const View file{bytes.data(),bytes.size()};
        const auto offset = file.word(24);
        const auto body = file.sub(offset,file.size-offset);
        Gff hierarchy(std::move(bytes),"MMH ");
        Gff mesh(game.read(hierarchy.root().text(MMHModelHierarchyModelDataName)),"MESH");
        Rig rig;
        rig.visit(hierarchy.root());
        if (base.nodes.empty()) {
            base.nodes = rig.nodes;
            base.byBone = rig.byBone;
        }
        require(!rig.parts.empty(),"Missing skinned model parts");
        for (const auto &[part,transform] : rig.parts) {
            Surface surface;
            if (!model.socket.empty()) {
                const Word id = base.find(model.socket);
                require(id<base.nodes.size(),"Missing weapon socket on body rig");
                surface.rigid = true;
                surface.bones.push_back(paletteIndex(palette,id));
                surface.attachment = base.nodes[id].bind*transform;
                surface.attachment[3].y += model.displacement;
            } else surface.bones = remap(part,body,rig,base,palette,model.head,rest,loop);
            const auto key = data::lower(part.text(MMHName));
            const auto node = model.head ? outfit.morph.find(key) : outfit.morph.end();
            const auto &morph = node==outfit.morph.end() ? unchanged : node->second;
            if (!morph.positions.empty()) applied.insert(key);
            const auto group = data::lower(part.text(MMHMeshGroupName));
            auto maps = material(game,part.text(MMHMaterialObject));
            for (const auto &[name,value] : morph.textures) maps[name] = value;
            const bool alpha = model.lashes || maps.count("mml_tpackedtexture");
            if (alpha) surface.flags |= cutout;
            surface.texture = pack.texture(characterTexture(game,maps,model,morph,maxSize),maxSize,alpha);
            const auto before = pack.meshes.size();
            for (auto chunk : mesh.root().children(MeshChunks))
                if (data::lower(chunk.text(Name)) == group) equipment(pack,mesh.root(),chunk,surface,morph);
            require(pack.meshes.size()>before,"Unmatched equipment group");
        }
    }
    for (const auto &[name,node] : outfit.morph)
        require(node.positions.empty() || applied.count(name),"Unused face morph stream");
    bake(pack,first,base,palette,rest,loop,samples);
}

void skinCharacter(Pack &pack, const data::Installation &game, const Outfit &outfit, Word maxSize)
{
    skin(pack,game,outfit,maxSize,Clip(game.read("mov.pausewalkf.ani")),Clip(game.read("mov.walkf.ani")),0);
}

float skinIdle(Pack &pack, const data::Installation &game, const Outfit &outfit, Word maxSize,
               const std::string &animation, Word totalFrames)
{
    require(totalFrames>=3 && totalFrames<=600,"Invalid resident frame count");
    const Clip idle(game.read(animation));
    skin(pack,game,outfit,maxSize,idle,idle,totalFrames-1);
    return idle.duration;
}
} // namespace dao::vita::convert
