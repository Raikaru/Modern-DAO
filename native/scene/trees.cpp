#include "internal.h"
#include "protocol.h"

namespace dao::scene {
namespace {
std::string diffuse(const char *const *paths)
{
    if (!paths || !paths[0]) return {};
    auto name = data::lower(paths[0]);
    const auto slash = name.find_last_of("/\\");
    if (slash != std::string::npos) name.erase(0, slash+1);
    return name.substr(0, name.find_last_of('.')) + ".dds";
}
} // namespace

Model Builder::tree(const std::string &name)
{
    if (!game.contains(name)) return {};
    const auto input = game.read(name);
    dao_tree::Tree tree;
    if (!tree.LoadTree(input.data(), Word(input.size()))) return {};
    tree.SetTreeSize(-1,-1);
    require(tree.Compute(nullptr, 1, true), "Cached vegetation is incomplete");
    dao_tree::Geometry g;
    tree.GetGeometry(g, 15);
    dao_tree::Bank maps;
    tree.GetMapBank(maps);
    const Word canopy = texture(diffuse(maps.compositeMaps), true, 4096);
    const Word bark = texture(diffuse(maps.branchMaps), false, 1024);
    const Word distant = g.billboardCount ? texture(diffuse(maps.billboardMaps), true) : 0;
    Model parts;
    Part part;
    auto finish = [&]() {
        commit(part);
        if (part.draw.count) {
            part.farDistance = distant ? 85.f : 100.f;
            parts.push_back(part);
        }
        part = {};
        part.draw.first = Word(result.geometry.indices.size());
    };
    part.draw.first = Word(result.geometry.indices.size());
    for (unsigned kind = 0; kind < 2; ++kind) {
        const auto &mesh = g.indexed[kind];
        if (!mesh.unk00 || !mesh.vertexCount || !mesh.stripCounts[0]) continue;
        require(mesh.positions && mesh.normals && mesh.texCoords[0], "Missing static tree stream");
        part.draw.texture = kind || !bark ? canopy : bark;
        // Some dormant branch vertices contain NaNs. Materialize vertices
        // referenced by the selected LOD only.
        std::vector<Word> remap(mesh.vertexCount, data::nullRef);
        auto get = [&](Word i) -> Word {
            Word &out = remap.at(i);
            if (out == data::nullRef)
                out = vertex(glm::make_vec3(&mesh.positions[i*3]), glm::make_vec2(&mesh.texCoords[0][i*2]),
                             glm::make_vec3(&mesh.normals[i*3]));
            return out;
        };
        for (int strip = 0; strip < mesh.stripCounts[0]; ++strip) {
            const auto *indices = static_cast<const Word *>(mesh.strips[0][strip]);
            for (int j = 2; j < mesh.stripLengths[0][strip]; ++j) {
                auto a = indices[j-2], b = indices[j-1], c = indices[j];
                if (a == b || b == c || c == a) continue;
                if (j & 1) std::swap(a,b);
                const Word x = get(a), y = get(b), z = get(c);
                triangle(x,y,z);
            }
        }
        finish();
    }

    if (g.unkC0 && g.leafLods[0].numLeaves) {
        part.draw.texture = canopy;
        const auto &leaves = g.leafLods[0];
        require(leaves.centerCoords && leaves.cornerNormals && leaves.tangents && leaves.binormals,
                "Missing leaf frame");
        for (int i = 0; i < leaves.numLeaves; ++i) {
            const auto &card = leaves.cards[leaves.cardIndices[i]];
            const vec3 center = glm::make_vec3(leaves.centerCoords+3*i);
            const auto first = Word(result.geometry.vertices.size());
            const glm::mat3 basis(glm::make_vec3(leaves.tangents+12*i), glm::make_vec3(leaves.binormals+12*i),
                                  glm::make_vec3(leaves.cornerNormals+12*i));
            if (card.mesh) {
                const auto &mesh = *card.mesh;
                require(mesh.positions && mesh.texCoords && mesh.normals && mesh.indices && mesh.indexCount%3 == 0,
                        "Incomplete leaf mesh");
                for (Word j = 0; j < mesh.vertexCount; ++j)
                    vertex(center + basis*glm::make_vec3(mesh.positions[j]), glm::make_vec2(mesh.texCoords[j]),
                           basis*glm::make_vec3(mesh.normals[j]));
                auto index = [&](int j) {
                    require(Word(mesh.indices[j]) < mesh.vertexCount, "Leaf index outside mesh");
                    return first + Word(mesh.indices[j]);
                };
                for (int j = 0; j < mesh.indexCount; j += 3) triangle(index(j),index(j+1),index(j+2));
            } else {
                require(card.texCoords, "Missing leaf texture coordinates");
                for (int j = 0; j < 4; ++j) {
                    const float x = (j==0 || j==3 ? 1.f : 0.f) - card.pivotX;
                    const float y = (j<2 ? 1.f : 0.f) - card.pivotY;
                    vertex(center + basis * vec3(x*card.width,y*card.height,0), glm::make_vec2(card.texCoords[j]),
                           glm::make_vec3(leaves.cornerNormals+12*i+3*j));
                }
                triangle(first,first+1,first+2);
                triangle(first,first+2,first+3);
            }
        }
        finish();
    }
    if (distant && g.billboardData) {
        // A single facing from the atlas is used at distance. Wind and
        // interpolation between neighbouring azimuths are not simulated.
        part.draw.texture = distant;
        part.billboard = true;
        part.nearDistance = 85.f;
        const auto first = Word(result.geometry.vertices.size());
        for (int j = 0; j < 4; ++j) {
            const float x = g.billboardWidth * (j==0 || j==3 ? .5f : -.5f);
            vertex({x,0,j<2 ? g.billboardHeight : 0.f}, glm::make_vec2(g.billboardData+2*j), {0,-1,.35f});
        }
        triangle(first,first+1,first+2);
        triangle(first,first+2,first+3);
        commit(part);
        parts.push_back(part);
    }
    return parts;
}
} // namespace dao::scene
