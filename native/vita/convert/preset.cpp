#include "preset.h"
#include "scene/internal.h"
#include <expat.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <set>

namespace dao::vita::convert {
namespace {
using namespace Gff4::FieldId;
using data::Gff;
using glm::vec3;
using glm::vec4;
using scene::require;
using Positions = std::vector<vec3>;
using Surfaces = std::map<std::string,Positions>;

struct Config {
    DalishPresets presets;
    std::vector<std::string> path;
    std::set<std::string> names;
    bool failed = false;

    static void XMLCALL start(void *context, const XML_Char *tag, const XML_Char **fields)
    {
        auto &cfg = *static_cast<Config *>(context);
        if (cfg.failed) return;
        try {
            auto &path = cfg.path;
            path.push_back(data::lower(tag));
            require(path.size()<=16 && path.front()=="morph_config","Invalid morph config root");
            if (path.back()!="resource") return;
            std::string name;
            for (; *fields; fields+=2)
                if (data::lower(fields[0])=="name") name = data::lower(fields[1]);
            if (path.size()==3 && path[1]=="tattoo_colors" && cfg.presets.tattoo.empty())
                cfg.presets.tattoo = name;
            if (path.size()!=4 || path[1]!="heads") return;
            const Word gender = path[2]=="elf_male" ? 1 : path[2]=="elf_female" ? 2 : 0;
            if (!gender) return;
            require(name.size()>4 && name.size()<=33 && name.substr(name.size()-4)==".mop",
                    "Invalid Dalish preset name");
            name.resize(name.size()-4);
            require(name.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz_-")==std::string::npos &&
                    cfg.names.insert(name).second && cfg.names.size()<=128,"Invalid Dalish preset list");
            cfg.presets.heads.push_back({gender,name});
        } catch (...) { cfg.failed = true; }
    }
    static void XMLCALL end(void *context, const XML_Char *)
    {
        auto &cfg = *static_cast<Config *>(context);
        if (!cfg.failed) cfg.path.pop_back();
    }
};

void surfaces(Gff::Record node, Gff::Record mesh, Surfaces &out, unsigned depth = 0)
{
    require(depth<64,"Invalid morph hierarchy");
    if (node.tag()=="mshh") {
        const auto name = data::lower(node.text(MMHName));
        const auto group = data::lower(node.text(MMHMeshGroupName));
        for (auto chunk : mesh.children(MeshChunks)) {
            if (data::lower(chunk.text(Name))!=group) continue;
            const auto count = chunk.number(MeshChunkVertexCount);
            const auto stride = chunk.number(MeshChunkVertexSize);
            require(count && count<=maxMeshVertices && stride>=12 && stride<=1024,
                    "Invalid morph mesh size");
            const auto bytes = mesh.blob(MeshVertexData).sub(chunk.number(MeshChunkVertexOffset),count*stride);
            for (auto decl : chunk.children(MeshChunkVertexDeclarator)) {
                if (decl.number(MeshVertexDeclaratorStream) || decl.number(MeshVertexDeclaratorUsage) ||
                    decl.number(MeshVertexDeclaratorUsageIndex)) continue;
                const auto type = decl.number(MeshVertexDeclaratorDatatype);
                const auto offset = decl.number(MeshVertexDeclaratorOffset);
                auto &positions = out[name];
                require((type==2 || type==3) && offset<=stride-12 && positions.empty(),
                        "Invalid morph vertex stream");
                positions.reserve(count);
                for (Word i=0; i<count; ++i) {
                    const auto v = bytes.get<vec3>(i*stride+offset);
                    require(scene::finite(v),"Non-finite morph position");
                    positions.push_back(v);
                }
            }
        }
    }
    if (node.has(MMHChildren))
        for (auto child : node.children(MMHChildren)) surfaces(child,mesh,out,depth+1);
}

void readModel(const data::Installation &game, const std::string &model, Surfaces &out)
{
    Gff hierarchy(game.read(model),"MMH ");
    Gff mesh(game.read(hierarchy.root().text(MMHModelHierarchyModelDataName)),"MESH");
    surfaces(hierarchy.root(),mesh.root(),out);
}

void materialValues(Gff::Record row, Outfit &outfit)
{
    for (auto t : row.children(MorphTextures)) {
        auto &textures = outfit.morph[data::lower(t.text(MorphTexNodeName))].textures;
        const auto value = data::lower(t.text(MorphTexName));
        if (!value.empty()) textures[data::lower(t.text(MorphTexParamName))] = value;
    }
    const auto field = [&](Gff::Record p, Word index) -> vec4 & {
        require(index<64,"Invalid morph parameter index");
        auto &node = outfit.morph[data::lower(p.text(MorphMatNodeName))];
        auto &values = node.parameters[data::lower(p.text(MorphMatParamName))];
        if (values.size()<=index) values.resize(index+1,vec4(0));
        return values[index];
    };
    // Scalar parameters index individual components. Vector parameters
    // address complete rows and take precedence when both are present.
    for (auto p : row.children(MorphMatParams)) {
        const auto i = p.number(MorphMatParamIndex);
        if (i==data::nullRef) continue;
        const auto value = p.get<float>(MorphMatParamValue);
        require(std::isfinite(value),"Invalid morph component");
        field(p,i/4)[i%4] = value;
    }
    for (auto p : row.children(MorphMatVecParams)) {
        const auto value = p.get<vec4>(MorphMatParamVector);
        require(scene::finite(vec3(value)) && std::isfinite(value.w),"Invalid morph vector");
        field(p,p.number(MorphMatParamIndex)) = value;
    }
}
} // namespace

DalishPresets dalishPresets(data::Bytes xml)
{
    while (!xml.empty() && !xml.back()) xml.pop_back();
    require(!xml.empty() && xml.size()<=1024*1024,"Invalid morph configuration size");
    const auto *text = reinterpret_cast<const char *>(xml.data());
    const std::string_view view(text,xml.size());
    require(view.find("<!DOCTYPE")==view.npos && view.find("</morph_config>")!=view.npos,
            "Unsupported morph configuration");
    Config cfg;
    std::unique_ptr<XML_ParserStruct,decltype(&XML_ParserFree)> parser(XML_ParserCreate(nullptr),XML_ParserFree);
    require(bool(parser),"Morph XML parser unavailable");
    XML_SetUserData(parser.get(),&cfg);
    XML_SetStartElementHandler(parser.get(),Config::start);
    XML_SetEndElementHandler(parser.get(),Config::end);
    require(XML_Parse(parser.get(),text,int(xml.size()),XML_TRUE)==XML_STATUS_OK &&
            !cfg.failed && cfg.path.empty() && !cfg.presets.heads.empty() && !cfg.presets.tattoo.empty(),
            "Incomplete character creation configuration");
    return std::move(cfg.presets);
}

// Adjacent vertices can repeat at UV or normal seams. The two meshes
// generally split different seams, even for faces with the same topology.
bool applyTarget(Positions &out, const Positions &base, const Positions &target, float weight)
{
    require(!base.empty() && out.size()==base.size() && std::isfinite(weight),"Invalid morph input");
    const auto distinct = [](const Positions &p) {
        std::size_t count = 0;
        for (std::size_t i=0; i<p.size(); ++i)
            count += !i || p[i]!=p[i-1];
        return count;
    };
    if (distinct(base)!=distinct(target)) return false;
    std::size_t j = 0;
    for (std::size_t i=0; i<base.size(); ++i) {
        if (i && base[i]!=base[i-1]) {
            do { ++j; } while (target[j]==target[j-1]);
        }
        // Each contribution is relative to the unchanged base, including
        // the negative weights compensating for the common human mesh.
        out[i] += (target[j]-base[i])*weight;
    }
    return true;
}

void applyPreset(const data::Installation &game, Gff::Record row, Outfit &outfit,
                 const Tint &ink)
{
    materialValues(row,outfit);
    // GUIPaperdoll::BuildTattooList / SetTattoo: Dalish creation selects
    // the first nonempty pattern with the default chargenmorphcfg colour.
    auto &face = outfit.morph["facem1"];
    face.textures["mml_ttattoomask"] = "uh_tat_ed1_0t";
    auto &tattoo = face.parameters["mml_vtattooparameters"];
    tattoo.assign(5,vec4(ink.rgb[0],1));
    tattoo[0] = vec4(0,0,1,0);

    Surfaces base;
    for (const auto &part : outfit.parts)
        if (part.head) readModel(game,part.model,base);
    require(base.count("facem1"),"Missing face mesh");
    std::vector<std::pair<std::string,float>> weights;
    for (auto target : row.children(MorphModelParams)) {
        const auto weight = target.get<float>(MorphModelValue);
        require(std::isfinite(weight),"Invalid morph weight");
        const auto key = data::lower(target.text(MorphModelName));
        const auto it = std::find_if(weights.begin(),weights.end(),[&](const auto &w) { return w.first==key; });
        if (it!=weights.end()) it->second = weight;
        else weights.emplace_back(key,weight);
        require(weights.size()<=512,"Too many morph targets");
    }
    for (const auto &[key,weight] : weights) {
        if (std::abs(weight)<.001f) continue;
        Surfaces targets;
        readModel(game,key+".mmh",targets);
        for (const auto &[name,target] : targets) {
            const auto it = base.find(name);
            if (it==base.end()) continue;
            auto &out = outfit.morph[name].positions;
            if (out.empty()) out = it->second;
            // The engine skips incompatible surfaces in otherwise valid targets.
            applyTarget(out,it->second,target,weight);
        }
    }
}
} // namespace dao::vita::convert
