#include "pack.h"

#include <algorithm>
#include <cmath>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <tuple>

namespace dao::vita::convert {
namespace {
using glm::vec3;
using glm::vec4;

vec3 point(const Vertex &p) { return {p.x,p.y,p.z}; }

// A tree's branches, leaf cards and authored billboard share the same
// placement. Use a common LOD center so the two representations trade
// places on the same frame, including when viewed from above.
std::vector<bool> treeDistances(Pack &pack)
{
    using Transform = std::array<float,16>;
    std::map<Transform,std::vector<size_t>> trees;
    for (size_t i = 0; i < pack.instances.size(); ++i) {
        Transform key;
        std::copy_n(pack.instances[i].model,16,key.begin());
        trees[key].push_back(i);
    }
    std::vector<bool> paired(pack.instances.size(),false);
    for (const auto &entry : trees) {
        const auto &parts = entry.second;
        auto card = std::find_if(parts.begin(),parts.end(),[&](size_t i) {
            return pack.meshes.at(pack.instances[i].mesh).flags & billboard;
        });
        if (card == parts.end()) continue;
        auto &distant = pack.instances[*card];
        const auto old = distant.nearDistance;
        if (old <= 0) continue;
        const auto center = glm::make_vec3(distant.center);
        const float change = std::min(old,glm::clamp(22.f+1.25f*distant.radius,28.f,46.f));
        for (size_t i : parts) {
            auto &draw = pack.instances[i];
            if (draw.farDistance != old || draw.nearDistance >= change) continue;
            draw.radius += glm::length(glm::make_vec3(draw.center)-center);
            std::copy_n(distant.center,3,draw.center);
            draw.farDistance = change;
            paired[i] = true;
            distant.nearDistance = change;
        }
    }
    return paired;
}

// Build a second draw for distant, dense scenery. Collapse short interior
// edges only. All copies of a position move together, preserving the UVs and
// normals on either side of a seam. Leave open boundaries in place so
// independently processed pieces still meet.
// Return the original ID if the saving is too small to justify a second LOD.
Word distantMesh(Pack &pack, Word id, float tolerance)
{
    const Mesh mesh = pack.meshes.at(id);
    const auto *vertices = pack.vertices.data()+mesh.firstVertex;
    const auto *indices = pack.indices.data()+mesh.firstIndex;
    const auto pos = [&](Word i) { return point(vertices[i]); };
    const Word n = mesh.vertexCount;
    std::vector<std::vector<Word>> incident(n);
    std::vector<Word> edges, parent(n), weld(n);
    std::map<std::array<float,3>,Word> positions;
    std::vector<bool> locked(n,false);
    for (Word i = 0; i < n; ++i) {
        const auto p = pos(i);
        weld[i] = positions.emplace(std::array<float,3>{p.x,p.y,p.z},i).first->second;
        parent[i] = i;
    }
    auto corner = [&](Word i){ return weld[indices[i]]; };
    for (Word i = 0; i < mesh.indexCount; i+=3) {
        for (Word j = 0; j < 3; ++j) {
            const Word a = corner(i+j), b = corner(i+(j+1)%3);
            incident[a].push_back(i);
            edges.push_back((std::min(a,b)<<16) | std::max(a,b));
        }
    }
    std::sort(edges.begin(),edges.end());
    std::vector<std::pair<float,Word>> candidates;
    for (size_t i = 0, next; i < edges.size(); i = next) {
        const Word edge = edges[i], a = edge>>16, b = edge&65535;
        next = i+1;
        while (next < edges.size() && edges[next]==edge) ++next;
        if (next-i != 2) {
            locked[a] = locked[b] = true;
            continue;
        }
        const float distance = glm::length(pos(a)-pos(b));
        if (distance > tolerance || a==b) continue;
        candidates.emplace_back(distance,edge);
    }
    std::sort(candidates.begin(),candidates.end());
    auto collapse = [&](Word from, Word to) {
        if (locked[from]) return false;
        for (Word i : incident[from]) {
            Word a = parent[corner(i)], b = parent[corner(i+1)], c = parent[corner(i+2)];
            if (a==b || b==c || c==a || a==to || b==to || c==to) continue;
            if (b==from) { b=c; c=a; }
            else if (c==from) { c=b; b=a; }
            const auto first = glm::cross(pos(b)-pos(from),pos(c)-pos(from));
            const auto next = glm::cross(pos(b)-pos(to),pos(c)-pos(to));
            if (glm::dot(first,next) <= .3f*glm::length(first)*glm::length(next)) return false;
        }
        parent[from] = to;
        // No chained collapses, so every displaced vertex stays within
        // tolerance of the original surface throughout the pass.
        locked[to] = true;
        return true;
    };
    for (const auto &entry : candidates) {
        const Word a = entry.second>>16, b = entry.second&65535;
        if (parent[a]!=a || parent[b]!=b) continue;
        if (!collapse(a,b)) collapse(b,a);
    }
    std::vector<std::uint16_t> out;
    for (Word i = 0; i < mesh.indexCount; i+=3) {
        Word a = parent[corner(i)], b = parent[corner(i+1)], c = parent[corner(i+2)];
        if (a==b || b==c || c==a) continue;
        for (Word j = 0; j < 3; ++j) out.push_back(indices[i+j]);
    }
    if (out.empty() || out.size()*5 > mesh.indexCount*4) return id;
    Mesh reduced{Word(pack.vertices.size()),0,Word(pack.indices.size()),Word(out.size()),mesh.texture,mesh.flags};
    std::vector<Word> local(n,data::nullRef);
    for (auto index : out) {
        auto &mapped = local[index];
        if (mapped==data::nullRef) {
            mapped = reduced.vertexCount++;
            auto copy = pack.vertices[mesh.firstVertex+index];
            const auto p = point(pack.vertices[mesh.firstVertex+parent[weld[index]]]);
            copy.x = p.x; copy.y = p.y; copy.z = p.z;
            pack.vertices.push_back(copy);
        }
        pack.indices.push_back(std::uint16_t(mapped));
    }
    pack.meshes.push_back(reduced);
    return Word(pack.meshes.size()-1);
}

void addDetail(Pack &pack, std::vector<bool> &paired)
{
    struct Detail { Word mesh = data::nullRef; float tolerance = 0; };
    std::vector<Detail> levels(pack.meshes.size());
    const size_t count = pack.instances.size();
    for (size_t i = 0; i < count; ++i) {
        auto &draw = pack.instances[i];
        const auto &mesh = pack.meshes.at(draw.mesh);
        if (paired[i] || mesh.indexCount < 900 || (mesh.flags & (cutout|billboard|player))) continue;
        const float scale = glm::length(glm::make_vec3(draw.model));
        if (scale < 1.e-5f) continue;
        auto &level = levels[draw.mesh];
        if (level.mesh == data::nullRef) {
            level.tolerance = glm::clamp(.025f*draw.radius/scale,.08f,.24f);
            level.mesh = distantMesh(pack,draw.mesh,level.tolerance);
        }
        if (level.mesh == draw.mesh) continue;
        // Limit the transition error to about three pixels at 544p.
        const float split = std::max(18.f,170.f*level.tolerance*scale+draw.radius);
        if (split <= draw.nearDistance || split >= draw.farDistance) continue;
        auto distant = draw;
        draw.farDistance = distant.nearDistance = split;
        distant.mesh = level.mesh;
        pack.instances.push_back(distant);
        paired[i] = true;
        paired.push_back(true);
    }
}

void merge(Pack &pack, const std::vector<Instance> &members, Word flags)
{
    auto merged = members.front();
    const auto texture = pack.meshes.at(merged.mesh).texture;
    merged.mesh = Word(pack.meshes.size());
    merged.tint = 0xffffffffu;
    const glm::mat4 identity(1);
    std::copy_n(glm::value_ptr(identity),16,merged.model);
    Mesh mesh{Word(pack.vertices.size()),0,Word(pack.indices.size()),0,texture,flags};
    vec3 lo(1.e9f), hi(-1.e9f);
    for (const auto &draw : members) {
        const auto &src = pack.meshes.at(draw.mesh);
        const auto model = glm::make_mat4(draw.model);
        const auto normal = glm::transpose(glm::inverse(glm::mat3(model)));
        const auto tint = glm::unpackUnorm4x8(draw.tint);
        for (Word i = 0; i < src.indexCount; ++i) {
            const Word index = mesh.vertexCount+pack.indices.at(src.firstIndex+i);
            pack.indices.push_back(std::uint16_t(index));
        }
        for (Word i = 0; i < src.vertexCount; ++i) {
            Vertex v = pack.vertices.at(src.firstVertex+i);
            const vec3 p = model * vec4(point(v),1);
            lo = glm::min(lo,p);
            hi = glm::max(hi,p);
            v.x = p.x; v.y = p.y; v.z = p.z;
            vec3 n = normal*vec3(v.nx,v.ny,v.nz);
            n *= 127.f/std::sqrt(std::max(1.e-10f,glm::dot(n,n)));
            v.nx = std::int8_t(std::lround(n.x));
            v.ny = std::int8_t(std::lround(n.y));
            v.nz = std::int8_t(std::lround(n.z));
            v.rgba = glm::packUnorm4x8(glm::unpackUnorm4x8(v.rgba)*tint);
            pack.vertices.push_back(v);
        }
        mesh.vertexCount += src.vertexCount;
        mesh.indexCount += src.indexCount;
    }
    const auto center = (lo+hi)*.5f;
    std::copy_n(glm::value_ptr(center),3,merged.center);
    merged.radius = glm::length(hi-lo)*.5f;
    pack.meshes.push_back(mesh);
    pack.instances.push_back(merged);
}

// Drop source geometry when the last placement has been batched. Static
// vertices are contiguous and never shared between mesh records.
void compact(Pack &pack)
{
    std::vector<Word> keep(pack.meshes.size(),data::nullRef);
    for (const auto &draw : pack.instances) keep.at(draw.mesh) = 0;
    Word meshCount = 0, vertices = 0, indices = 0;
    for (size_t i = 0; i < pack.meshes.size(); ++i) {
        if (keep[i] == data::nullRef) continue;
        keep[i] = meshCount;
        Mesh m = pack.meshes[i];
        if (m.firstVertex < vertices || m.firstIndex < indices ||
            size_t(m.firstVertex)+m.vertexCount > pack.vertices.size() ||
            size_t(m.firstIndex)+m.indexCount > pack.indices.size())
            throw std::runtime_error("Invalid static mesh storage order");
        for (Word j = 0; j < m.vertexCount; ++j) pack.vertices[vertices+j] = pack.vertices[m.firstVertex+j];
        for (Word j = 0; j < m.indexCount; ++j) pack.indices[indices+j] = pack.indices[m.firstIndex+j];
        m.firstVertex = vertices;
        m.firstIndex = indices;
        vertices += m.vertexCount;
        indices += m.indexCount;
        pack.meshes[meshCount++] = m;
    }
    for (auto &draw : pack.instances) draw.mesh = keep.at(draw.mesh);
    pack.meshes.resize(meshCount);
    pack.vertices.resize(vertices);
    pack.indices.resize(indices);
}
} // namespace

void Pack::simplify()
{
    if (!skins.empty()) throw std::runtime_error("Static batching must precede character conversion");
    auto paired = treeDistances(*this);
    addDetail(*this,paired);
    // Limit batching to inexpensive static pieces. This trades some shared
    // geometry for fewer GXM calls while preserving room and distance culls.
    using Cell = std::tuple<int,int,int,Word,Word,Word,float,float>;
    std::map<Cell,std::vector<Instance>> cells;
    auto source = std::move(instances);
    instances.clear();
    for (size_t i = 0; i < source.size(); ++i) {
        auto draw = source[i];
        const auto &mesh = meshes.at(draw.mesh);
        if ((mesh.flags & (billboard|player)) || paired[i]) {
            instances.push_back(draw);
            continue;
        }
        if (mesh.vertexCount > 256 || draw.radius > 8 || draw.nearDistance > 0) {
            instances.push_back(draw);
            continue;
        }
        const auto key = [](float v){ return int(std::floor(v/10)); };
        const Cell cell{key(draw.center[0]),key(draw.center[1]),key(draw.center[2]),mesh.texture,
                        mesh.flags | twoSided,draw.roomMask,draw.nearDistance,draw.farDistance};
        cells[cell].push_back(draw);
    }
    for (const auto &[cell,objects] : cells) {
        std::vector<Instance> batch;
        Word count = 0;
        const Word flags = std::get<4>(cell);
        auto finish = [&]() {
            if (batch.size()==1) instances.push_back(batch.front());
            else if (!batch.empty()) merge(*this,batch,flags);
            count = 0;
            batch.clear();
        };
        for (auto draw : objects) {
            const auto size = meshes.at(draw.mesh).vertexCount;
            if (count+size > maxMeshVertices) finish();
            batch.push_back(draw);
            count += size;
        }
        finish();
    }
    compact(*this);
}
} // namespace dao::vita::convert
