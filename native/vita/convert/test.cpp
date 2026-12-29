#include "pack.h"
#include "data/dds.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace dao::vita::convert {
namespace {
void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

void localIndices()
{
    gfx::Geometry source;
    std::vector<Skin> weights;
    // Fill the first draw exactly. The next triangle shares two vertices.
    for (Word i = 0; i <= maxMeshVertices; ++i) {
        source.vertices.push_back({float(i),0,0,0,0,0,0,1});
        weights.push_back({{std::uint8_t(i%11),0,0,0},{255,0,0,0}});
        if (i>=2) source.indices.insert(source.indices.end(),{i-2,i-1,i});
    }
    Pack out;
    std::vector<Word> local(source.vertices.size(),data::nullRef);
    out.geometry(source,0,Word(source.indices.size()),0,player,local,&weights);
    check(out.meshes.size()==2 && out.meshes[0].vertexCount==maxMeshVertices &&
          out.meshes[1].vertexCount==3,"Unexpected mesh split");
    check(out.indices.size()==source.indices.size(),"Missing split triangles");
    for (const auto &m : out.meshes) {
        for (Word j = 0; j < m.indexCount; ++j) {
            const auto index = out.indices.at(m.firstIndex+j);
            const auto original = source.indices.at(m.firstIndex+j);
            check(index < m.vertexCount && out.vertices.at(m.firstVertex+index).x==float(original),
                  "Incorrect local triangle");
            check(out.skins.at(m.firstSkin+index).bone[0]==original%11,"Incorrect split skin");
        }
    }
    check(std::all_of(local.begin(),local.end(),[](auto i){ return i==data::nullRef; }),
          "Vertex remap survived a draw");
}

void textureLevels()
{
    // Exercise rectangular padding, 1xN and sub-block levels. Reuse the PC
    // DDS decoder to check BC1 and BC3 independently from the encoder.
    for (bool alpha : {false,true}) {
        gfx::Image source{2,8,{}};
        for (int i = 0; i < 16; ++i) {
            const auto a = std::uint8_t(alpha && (i&1) ? 0 : 255);
            source.rgba.insert(source.rgba.end(),{255,0,0,a});
        }
        Pack raw, bc;
        bc.compressed = true;
        raw.texture(source,8,alpha);
        bc.texture(source,8,alpha);
        const auto &t = bc.textures.front();
        check(t.levels==4 && t.bytes==(alpha ? 80u : 40u) && t.format==(alpha ? bc3 : bc1),
              "Incorrect block mip lengths");
        size_t rawAt = 0, blockAt = 0;
        Word w = t.width, h = t.height;
        for (Word level = 0; level < t.levels; ++level) {
            const size_t bytes = ((w+3)/4)*((h+3)/4)*(alpha ? 16 : 8);
            Bytes dds(128);
            auto put = [&](size_t at, Word value){ std::memcpy(dds.data()+at,&value,4); };
            std::memcpy(dds.data(),"DDS ",4);
            put(4,124); put(12,h); put(16,w); put(28,1);
            put(76,32); put(80,4); put(84,alpha ? 0x35545844 : 0x31545844);
            dds.insert(dds.end(),bc.pixels.begin()+blockAt,bc.pixels.begin()+blockAt+bytes);
            const auto decoded = data::decodeDds({dds.data(),dds.size()},true);
            check(std::equal(decoded.rgba.begin(),decoded.rgba.end(),raw.pixels.begin()+rawAt),
                  "Block round trip changed pixels");
            blockAt += bytes;
            rawAt += decoded.rgba.size();
            w = std::max(1u,w/2);
            h = std::max(1u,h/2);
        }
        check(rawAt==raw.pixels.size() && blockAt==bc.pixels.size(),"Unclaimed mip bytes");
    }
}

Instance placement(Word mesh, Word room, float x)
{
    Instance draw{};
    draw.mesh = mesh;
    draw.roomMask = room;
    draw.model[0] = draw.model[5] = draw.model[10] = draw.model[15] = 1;
    draw.model[12] = draw.center[0] = x;
    draw.radius = 2;
    return draw;
}

void spatialBatches()
{
    Pack out;
    out.vertices = {{0,0,0,0xffffffffu,0,0,0,0,127,0},
                    {1,0,0,0xffffffffu,0,0,0,0,127,0},
                    {0,1,0,0xffffffffu,0,0,0,0,127,0}};
    out.indices = {0,1,2};
    out.meshes.push_back({0,3,0,3,0,0});
    out.instances = {placement(0,1,1),placement(0,1,3),placement(0,2,1),placement(0,1,21)};
    out.simplify();
    check(out.instances.size()==3,"Wrong cell/room batching");
    const auto &merged = out.meshes.at(out.instances.front().mesh);
    check(merged.vertexCount==6 && out.vertices.at(merged.firstVertex).x==1 &&
          out.vertices.at(merged.firstVertex+3).x==3,"Merged transforms are incorrect");
    const auto before = out.instances.size();
    auto &near = out.instances.emplace_back(placement(0,0,50));
    near.farDistance = 85;
    out.meshes.push_back({Word(out.vertices.size()),3,Word(out.indices.size()),3,1,billboard});
    for (Word j = 0; j < 3; ++j) {
        const auto corner = out.vertices.at(j);
        out.vertices.push_back(corner);
        out.indices.push_back(std::uint16_t(j));
    }
    auto &far = out.instances.emplace_back(placement(Word(out.meshes.size()-1),0,50));
    far.nearDistance = 85;
    far.center[2] = 1;
    out.simplify();
    check(out.instances.size()==before+2,"Tree placement disappeared");
    const auto &a = out.instances[0], &b = out.instances[1];
    check(a.farDistance==b.nearDistance && a.farDistance<85 && a.center[2]==b.center[2],
          "Billboard transition mismatch");
}

void distantMesh()
{
    Pack out;
    constexpr Word side = 18;
    gfx::Geometry grid;
    for (Word y = 0; y < side; ++y) for (Word x = 0; x < side; ++x) {
        grid.vertices.push_back({.025f*x,.025f*y,0,0,0,0,0,1});
        const auto j = y*side+x;
        if (x && y) grid.indices.insert(grid.indices.end(),{j-side-1,j-side,j,j-side-1,j,j-1});
    }
    std::vector<Word> local(grid.vertices.size(),data::nullRef);
    out.geometry(grid,0,Word(grid.indices.size()),0,0,local);
    out.instances.push_back(placement(0,1,0));
    out.simplify();
    check(out.instances.size()==2 && out.meshes.size()==2 &&
          out.instances[0].farDistance==out.instances[1].nearDistance &&
          out.meshes[1].indexCount<out.meshes[0].indexCount,"Distant geometry was not reduced");
    const auto &m = out.meshes[1];
    const float edge = .025f*(side-1);
    unsigned boundary = 0;
    for (Word i = 0; i < m.vertexCount; ++i) {
        const auto &p = out.vertices[m.firstVertex+i];
        boundary += p.x==0 || p.y==0 || p.x==edge || p.y==edge;
    }
    check(boundary>=4*(side-1),"Open boundary vertices disappeared");
    for (Word i = 0; i < m.indexCount; i+=3) {
        auto corner = [&](Word j){ return out.vertices.at(m.firstVertex+out.indices.at(m.firstIndex+i+j)); };
        const auto a = corner(0), b = corner(1), c = corner(2);
        check((b.x-a.x)*(c.y-a.y) > (b.y-a.y)*(c.x-a.x),"Distant face flipped");
    }
}
} // namespace
} // namespace dao::vita::convert

int main()
{
    try {
        using namespace dao::vita::convert;
        localIndices();
        textureLevels();
        spatialBatches();
        distantMesh();
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
