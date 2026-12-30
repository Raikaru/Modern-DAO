#include "internal.h"

#include <expat.h>
#include <glm/gtc/packing.hpp>
#include <memory>
#include <sstream>

namespace dao::scene {
namespace {
struct Document {
    std::map<std::string, std::string> values;
    std::string library;
    bool ambiguous = false;
    bool failed = false;
};

void XMLCALL element(void *context, const XML_Char *tag, const XML_Char **attributes)
{
    auto &doc = *static_cast<Document *>(context);
    try {
        std::string name, texture, value;
        for (auto attr = attributes; *attr; attr += 2) {
            const auto key = data::lower(attr[0]);
            if (key == "name") name = data::lower(attr[1]);
            else if (key == "resname") texture = data::lower(attr[1]);
            else if (key == "value") value = attr[1];
        }
        const auto type = data::lower(tag);
        if (type == "texture") doc.values[name] = texture;
        if (type == "material") {
            if (!doc.library.empty() || name.empty()) doc.ambiguous = true;
            doc.library = name;
        }
        if (type == "defaultsemantic") {
            if (doc.values.count("semantic") || name.empty()) doc.ambiguous = true;
            doc.values["semantic"] = name;
        }
        if (type == "matrix4x4f" && name == "mml_muvscalevalues") doc.values[name] = value;
    } catch (...) {
        doc.failed = true;
    }
}

struct Attribute {
    Word type = data::nullRef, offset = 0;
    vec3 read(data::View v, vec3 fallback) const
    {
        switch (type) {
        case data::nullRef: return fallback;
        case 1: return vec3(v.get<vec2>(offset), 0);
        case 2: case 3: return v.get<vec3>(offset);
        case 15: return vec3(glm::unpackHalf2x16(v.word(offset)), 0);
        case 16: return vec3(glm::unpackHalf2x16(v.word(offset)),
                             glm::unpackHalf2x16(v.word(size_t(offset) + 4)).x);
        default: throw std::runtime_error("Unsupported mesh attribute type");
        }
    }
};
} // namespace

Surface Builder::material(std::string name)
{
    name = data::lower(name);
    if (name.find('.') == std::string::npos) name += ".mao";
    auto entry = materials.try_emplace(name);
    auto &surface = entry.first->second;
    if (!entry.second || !game.contains(name)) return surface;
    auto xml = game.read(name);
    require(xml.size() < 1024*1024, "Oversized material");
    std::unique_ptr<XML_ParserStruct, decltype(&XML_ParserFree)> parser(XML_ParserCreate(nullptr), XML_ParserFree);
    require(bool(parser), "Failed to create material parser");
    Document doc;
    XML_SetUserData(parser.get(), &doc);
    XML_SetStartElementHandler(parser.get(), element);
    while (!xml.empty() && xml.back()==0) xml.pop_back();
    require(XML_Parse(parser.get(), reinterpret_cast<const char *>(xml.data()), int(xml.size()), XML_TRUE)
            == XML_STATUS_OK && !doc.failed, "Invalid material");
    auto &values = doc.values;
    if (resolveFront && !doc.ambiguous) surface.materialFront = resolveFront(doc.library,values["semantic"]);
    if (!values["palette"].empty()) {
        surface.diffuse = texture(values["palette"], false);
        surface.maskA = texture(values["maska"], true);
        surface.maskB = texture(values["maska2"], true);
        if (surface.maskA && surface.maskB && surface.diffuse) {
            // One tiling rate for this first terrain shader. The original
            // material can specify a different repeat count for each layer.
            std::istringstream input(values["mml_muvscalevalues"]);
            float repeats = 0;
            input >> repeats;
            surface.repeats = repeats > 0 && repeats < 1024 ? repeats : 12.f;
        } else surface.diffuse = texture(values["lowlodmap"], false);
    } else {
        surface.alpha = values["semantic"].find("punch") != std::string::npos;
        surface.diffuse = texture(values["mml_tdiffuse"], surface.alpha);
        if (!surface.diffuse) surface.diffuse = texture(values["lowlodmap"], false);
    }
    return surface;
}

Part Builder::chunk(Gff::Record mesh, Gff::Record block, const Surface &surface)
{
    const size_t nv = block.number(MeshChunkVertexCount), ni = block.number(MeshChunkIndexCount);
    const size_t stride = block.number(MeshChunkVertexSize);
    const size_t offset = block.number(MeshChunkVertexOffset), first = block.number(MeshChunkStartIndex);
    const size_t base = block.number(MeshChunkBaseVertexIndex);
    const size_t indexSize = block.number(MeshChunkIndexFormat) == 0 ? 2 : 4;
    require(block.number(MeshChunkPrimitiveType) == 0 && ni%3 == 0 && nv < 4000000 && ni < 16000000 &&
            stride && stride <= 1024 && base == 0, "Unsupported mesh layout");
    const auto vertices = mesh.blob(MeshVertexData).sub(offset, nv*stride);
    const auto indices = mesh.blob(MeshIndexData).sub(first*indexSize, ni*indexSize);
    Attribute pos, normal, uv, light;
    for (auto decl : block.children(MeshChunkVertexDeclarator)) {
        if (decl.number(MeshVertexDeclaratorStream) != 0) continue;
        const Attribute attr{decl.number(MeshVertexDeclaratorDatatype), decl.number(MeshVertexDeclaratorOffset)};
        const auto index = decl.number(MeshVertexDeclaratorUsageIndex);
        switch (decl.number(MeshVertexDeclaratorUsage)) {
        case 0: if (!index) pos = attr; break;
        case 3: if (!index) normal = attr; break;
        case 5: if (!index) uv = attr; else if (index == 1) light = attr; break;
        }
    }
    require(pos.type != data::nullRef, "Missing mesh positions");
    Part part;
    auto &draw = part.draw;
    draw.texture = surface.diffuse;
    draw.maps = {surface.maskA, surface.maskB, 0};
    draw.first = Word(result.geometry.indices.size());
    part.tiling = surface.repeats;
    part.uvLight = light.type != data::nullRef || part.tiling > 0;
    const Word start = Word(result.geometry.vertices.size());
    for (size_t i = 0; i < nv; ++i) {
        const auto v = vertices.sub(i*stride, stride);
        const auto tc = uv.read(v, vec3(0));
        vertex(pos.read(v, vec3(0)), vec2(tc), normal.read(v, vec3(0,0,1)), vec2(light.read(v, tc)));
    }
    auto index = [&](size_t i) {
        const Word j = indexSize == 2 ? indices.get<uint16_t>(i*2) : indices.word(i*4);
        require(j < nv, "Index outside mesh chunk");
        return start+j;
    };
    // Detect winding from the supplied normals. Mirrored or mixed meshes
    // and punch-through surfaces remain two-sided.
    unsigned positive = 0, negative = 0;
    auto point = [&](Word i) {
        const auto &p = result.geometry.vertices[i];
        return vec3(p.x,p.y,p.z);
    };
    for (size_t i = 0; i < ni; i += 3) {
        const Word a = index(i), b = index(i+1), c = index(i+2);
        triangle(a,b,c);
        const vec3 cross = glm::cross(point(b)-point(a), point(c)-point(a));
        const auto &v = result.geometry.vertices[a];
        const auto facing = glm::dot(cross, vec3(v.nx,v.ny,v.nz));
        positive += facing > 1e-8f;
        negative += facing < -1e-8f;
    }
    if (!surface.alpha && normal.type != data::nullRef && positive+negative && (!positive || !negative))
        draw.cull = positive ? gfx::Cull::frontCCW : gfx::Cull::frontCW;
    // An optional material check may veto the geometric winding. It must
    // never enable a face on a mixed mesh or reverse the surface.
    if (resolveFront && ni && draw.cull!=gfx::Cull::none && draw.cull!=surface.materialFront)
        unconfirmed.insert(draw.first);
    commit(part);
    return part;
}

void Builder::visit(Gff::Record node, Gff::Record mesh, const mat4 &parent,
                    Model &parts, unsigned depth, size_t &budget)
{
    require(depth < 64 && budget, "Invalid model hierarchy");
    --budget;
    if (!node.has(MMHChildren)) return;
    const auto children = node.children(MMHChildren);
    vec3 pos(0);
    glm::quat rot(1,0,0,0);
    float scale = 1;
    for (auto child : children) {
        if (child.tag() == "trsl") pos = child.get<vec3>(MMHTranslation);
        else if (child.tag() == "rota") rot = child.get<glm::quat>(MMHRotation);
        else if (child.tag() == "scal") scale = child.get<float>(MMHScale);
    }
    const auto local = parent * placement(pos, rot, scale);
    if (node.tag() == "mshh") {
        const auto materialName = node.text(MMHMaterialObject);
        const auto group = data::lower(node.text(MMHMeshGroupName));
        const auto surface = material(materialName);
        if (surface.diffuse) for (auto block : mesh.children(MeshChunks)) {
            if (data::lower(block.text(Name)) != group) continue;
            Part part = chunk(mesh, block, surface);
            part.local = local;
            part.id = node.text(MMHID);
            if (part.draw.count) parts.push_back(part);
        }
    }
    for (auto child : children)
        if (child.tag()=="node" || child.tag()=="mshh")
            visit(child, mesh, local, parts, depth+1, budget);
}

Model Builder::model(const std::string &name)
{
    if (!game.contains(name+".mmh")) return {};
    Gff hierarchy(game.read(name+".mmh"), "MMH ");
    const auto data = hierarchy.root().text(MMHModelHierarchyModelDataName);
    if (!game.contains(data)) return {};
    Gff mesh(game.read(data), "MESH");
    Model parts;
    size_t budget = 16384;
    visit(hierarchy.root(), mesh.root(), mat4(1), parts, 0, budget);
    return parts;
}

} // namespace dao::scene
