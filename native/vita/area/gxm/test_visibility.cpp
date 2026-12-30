#include "visibility.h"
#include "depth_order.h"
#include "index_order.h"
#include "winding.h"
#ifdef DAO_VISIBILITY_PACKS
#include "../pace/pace.h"
#include "../simd/simd.h"
#endif

#include <cstdio>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::gxm;
namespace gfx = dao::gfx;

void require(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

void order()
{
    struct Item { bool cut, blend; };
    const std::vector<Item> input{{true,false}, {false,false}, {true,false}, {false,false},
                                  {false,true}, {false,true}, {true,false}, {false,false}};
    std::vector<unsigned> visited;
    opaqueFirst(input, [&](const Item &item) { visited.push_back(unsigned(&item-input.data())); });
    require(visited == std::vector<unsigned>({1,3,0,2,4,5,7,6}), "Incorrect opaque pass ordering");
    opaqueFirst(std::vector<Item>{}, [](const Item &) { throw std::runtime_error("Empty draw list"); });
}

using Index = std::uint16_t;

void winding()
{
    using gfx::Cull;
    Mesh mesh{0,3,0,3,0,0};
    Vertex vertices[3]{};
    vertices[0].nz = 127;
    vertices[1].x = 1;
    vertices[2].y = 1;
    const Index triangles[] = {0,1,2, 0,2,1};
    const auto vote = [&] { return staticWinding(mesh,vertices,triangles); };
    require(vote() == Cull::frontCCW, "Lost front winding");
    require(staticWinding(mesh,vertices,triangles+3) == Cull::frontCW, "Lost reverse winding");
    mesh.indexCount = 6;
    require(vote() == Cull::none, "Mixed winding supplied a front face");
    mesh.indexCount = 3;
    vertices[1].z = 1;
    vertices[0].nx = 89;
    vertices[0].nz = 90;
    require(vote() == Cull::none, "Tangent normal within rounding error selected a sign");
    vertices[0].nx = 0;
    for (unsigned flag : {twoSided,cutout,billboard,player,placeable}) {
        mesh.flags = flag;
        require(vote() == Cull::none, "Unsupported surface became single-sided");
    }
    mesh.flags = 0;
    vertices[2] = vertices[1];
    require(vote() == Cull::none, "Degenerate triangle selected a sign");

    Instance object{};
    std::copy(gfx::identity.begin(),gfx::identity.end(),object.model);
    object.model[0] = 3;
    object.model[4] = .5f;
    object.model[12] = -1000;
    require(instanceWinding(Cull::frontCW,object) == Cull::frontCW, "Affine transform changed winding");
    object.tint = 0xfeffffff;
    require(instanceWinding(Cull::frontCCW,object) == Cull::none, "Fading instance became single-sided");
    object.tint = 0xffffffff;
    for (float scale : {-1.f,0.f,1.e-8f}) {
        object.model[0] = scale;
        require(instanceWinding(Cull::frontCW,object) == Cull::none, "Uncertain instance winding");
    }
}

void ties()
{
    // Simulate one pixel hit by several triangles in each draw. Use a
    // deliberately coarse depth buffer and independent alpha discards.
    struct Item { unsigned count; bool cut, blend, reverse, atClear = false; };
    std::vector<Item> draws{{6,false,false,true}, {6,true,false,true}, {0,true,false,false},
                            {6,false,false,true}, {6,true,false,true}, {6,false,false,false},
                            {6,false,true,true}, {6,true,false,true}, {6,false,false,true}};
    std::vector<int> sequence;
    stableDepth(draws,[&](const Item &d, DepthPass pass) {
        if (d.count) sequence.push_back(int(&d-draws.data()+1) * (pass == DepthPass::reverse ? -1 : 1));
    });
    require(sequence == std::vector<int>({6,-5,-4,-2,-1,7,8,9}), "Depth pass moved a blended draw");
    std::vector<Item> large{{6147,false,false,true,true}, {3,true,false,true}, {3,false,false,false}};
    stableDepth(large,[](const Item &, DepthPass pass) {
        require(pass == DepthPass::forward,"Over-budget depth prepass");
    });
    unsigned random = 1;
    for (unsigned pass = 0; pass < 8192; ++pass) {
        draws[3].reverse = (pass & 1) != 0;
        std::array<unsigned,18> fragments;
        for (auto &f : fragments) {
            random = random*1664525u+1013904223u;
            f = random >> 28;
        }
        for (unsigned i = 0; i < draws.size(); ++i)
            draws[i].atClear = (fragments[2*i]&7) == 7 || (fragments[2*i+1]&7) == 7;
        unsigned depth = 7, color = 0;
        auto emit = [&](const Item &d, DepthPass pass) {
            if (!d.count) return;
            const bool reverse = pass == DepthPass::reverse;
            require(!reverse || (d.reverse && !d.blend), "Unsupported reverse draw");
            for (unsigned t = 0; t < 2; ++t) {
                const unsigned i = 2*unsigned(&d-draws.data()) + (reverse ? 1-t : t);
                if (d.cut && (fragments[i] & 8)) continue;
                const unsigned z = fragments[i] & 7;
                if (pass == DepthPass::clear && z != depth) continue;
                if (z > depth || (reverse && z == depth)) continue;
                if (d.blend) color = 32*color + i+1;
                else { color = i+1; depth = z; }
            }
        };
        for (const auto &d : draws) emit(d,DepthPass::forward);
        const auto expected = color, z = depth;
        depth = 7; color = 0;
        stableDepth(draws,emit);
        require(color == expected && depth == z, "Changed a masked or coplanar surface");
    }
    const Bounds box{{0,0,.5f},{1,1,.25f}};
    auto m = gfx::identity;
    require(beforeFarPlane(box,m), "Ordinary depth rejected");
    m[11] = .25f;
    require(!beforeFarPlane(box,m), "Reversed a surface touching the far plane");
    m[11] -= .000001f;
    require(!beforeFarPlane(box,m), "No precision margin at the far plane");

    std::vector<Index> src(3*indicesPerRange+3), dst(src.size());
    for (unsigned i = 0; i < src.size(); ++i) src[i] = Index(i);
    for (auto count : {unsigned(src.size()), unsigned(src.size()-3)}) {
        reverseTriangles(dst.data(),src.data(),count);
        for (unsigned first = 0; first < count; first += indicesPerRange) {
            for (unsigned end = first; end < count+indicesPerRange; end += indicesPerRange) {
                IndexSpan span{first,std::min(end,count)-first};
                const auto r = reverseSpan(span,count);
                require(!(r.first % 6) && r.first+r.count <= count && r.count >= span.count &&
                        r.count-span.count <= 3, "Misaligned reverse span");
                for (unsigned j = 0; j < r.count; j += 3)
                    for (unsigned k = 0; k < 3; ++k)
                        require(dst[r.first+j+k] == src[first+r.count-j-3+k], "Reversed triangle winding");
            }
        }
    }
}

// Independent FIFO and oriented triangle multiset checks for the
// optional static ordering pass. Preserve repeated and degenerate faces.
unsigned misses(const Index *indices, unsigned count)
{
    std::array<Index,16> fifo;
    fifo.fill(0xffffu);
    unsigned loads = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto v = indices[i];
        if (std::find(fifo.begin(), fifo.end(), v) == fifo.end())
            fifo[loads++ % fifo.size()] = v;
    }
    return loads;
}

void permutation(const Index *original, const Index *ordered, unsigned count)
{
    auto sorted = [count](const Index *indices) {
        std::vector<std::array<Index,3>> triangles(count/3);
        for (auto &triangle : triangles) {
            std::copy_n(indices, 3, triangle.begin());
            indices += 3;
        }
        std::sort(triangles.begin(), triangles.end());
        return triangles;
    };
    require(sorted(original) == sorted(ordered), "An opaque triangle changed");
    unsigned before = 0, after = 0;
    for (unsigned i = 0; i < count; i += maxIndexBatch) {
        const auto n = std::min<unsigned>(maxIndexBatch, count-i);
        before += misses(original+i, n);
        after += misses(ordered+i, n);
    }
    require(2*after <= before, "Insufficient vertex reuse");
}

void reuse()
{
    // Interleave independent triangle fans, including a final partial
    // hardware draw and one zero-area face. Starts must stay word-aligned.
    std::vector<Index> indices;
    for (unsigned pass = 0; pass < 11; ++pass) {
        for (Index j = 0; j < 2048; ++j) {
            indices.push_back(j);
            indices.push_back(j+1);
            indices.push_back(j+2);
        }
    }
    indices.insert(indices.end(), {0,0,0});
    Mesh mesh{0,2050,0,unsigned(indices.size()),0,0};
    IndexOrder order;
    std::vector<Index> out;
    for (unsigned i = 0; i < 2; ++i) {
        const auto first = out.size();
        require(order.append(mesh,indices.data(),out), "Repeated vertices not grouped");
        require(!(out.size()%2) && out.size()-first == indices.size()+1, "Opaque alignment");
        permutation(indices.data(),out.data()+first,mesh.indexCount);
    }
    const auto previous = out;
    for (auto flag : {cutout,billboard,player}) {
        mesh.flags = flag;
        require(!order.append(mesh,indices.data(),out), "Order-sensitive geometry reordered");
    }
    mesh.flags = 0;
    std::fill(indices.begin(), indices.end(), 0);
    require(!order.append(mesh,indices.data(),out) && previous == out, "Ineffective order retained");
    out.resize(IndexOrder::capacity);
    require(!order.append(mesh,indices.data(),out), "Index budget exceeded");
}

// Independently transform each indexed point and intersect its outcode
// with the other points in the run. Every dropped run must lie entirely
// outside at least one common side plane.
void verify(const gfx::Matrix &clip, const Vertex *vertices, const std::uint16_t *indices,
            unsigned count, IndexSpan span)
{
    require(span.first <= count && span.count <= count - span.first &&
            !(span.first % 6) && !(span.count % 3), "Unaligned or out-of-bounds draw");
    for (unsigned at = 0; at < count; at += indicesPerRange) {
        if (at >= span.first && at < span.first + span.count) continue;
        unsigned mask = 15;
        const unsigned end = std::min(at + indicesPerRange, count);
        for (unsigned i = at; i < end; ++i) {
            const auto &v = vertices[indices[i]];
            auto transform = [&](unsigned row) {
                const auto *m = clip.data() + row * 4;
                return v.x*m[0] + v.y*m[1] + v.z*m[2] + m[3];
            };
            const float x = transform(0), y = transform(1), w = transform(3);
            mask &= (x < -w ? 1u : 0u) | (x > w ? 2u : 0u) |
                    (y < -w ? 4u : 0u) | (y > w ? 8u : 0u);
        }
        require(mask, "Rejected range can cover screen pixels");
    }
}

void boundaries()
{
    Mesh mesh{};
    mesh.indexCount = 3;
    require(!useBounds(mesh), "Tiny mesh entered secondary culling");
    mesh.indexCount = indicesPerRange;
    require(useBounds(mesh), "Static mesh bypassed secondary culling");
    mesh.flags = player;
    require(!useBounds(mesh), "Skinned mesh used bind-pose bounds");
    Vertex vertices[5]{};
    vertices[0].x = -4;
    vertices[1].x = 8;
    vertices[2].y = -8;
    vertices[3].y = 1;
    vertices[4].x = -1.00001f;
    std::vector<std::uint16_t> indices(3*indicesPerRange + 3, 0);
    std::fill_n(indices.begin()+indicesPerRange, indicesPerRange, 1);
    indices[indicesPerRange + 1] = 0; // crosses both sides
    std::fill_n(indices.begin()+2*indicesPerRange, indicesPerRange, 2);
    std::fill_n(indices.end()-3, 3, 1);
    const auto n = unsigned(indices.size());
    auto run = [&](const gfx::Matrix &m, unsigned first, unsigned count) {
        std::vector<Bounds> bounds;
        appendBounds(bounds, vertices, indices.data(), n);
        require(bounds.size() == 4, "Lost trailing triangle");
        const auto span = visibleSpan(bounds.data(), n, m);
        require(span.first == first && span.count == count, "Incorrect visible range");
        verify(m, vertices, indices.data(), n, span);
    };
    auto m = gfx::identity;
    run(m, indicesPerRange, indicesPerRange);
    m[0] = -1;
    run(m, indicesPerRange, indicesPerRange);
    indices[indicesPerRange + 1] = 1;
    run(m, 0, 0);
    indices.back() = 3; // exact contact at the edge
    run(m, 3*indicesPerRange, 3);
    indices.front() = 4; // near contact and hidden interior
    run(m, 0, n);
    m[15] = 10;
    run(m, 0, n);
    m = {};
    m[0] = m[12] = 500000; // large terms cancel at the near edge
    m[3] = m[15] = -1;
    std::fill(indices.begin(), indices.end(), 1);
    run(m, 0, n);
    require(visibleSpan(nullptr, n, m).count == n, "Missing bounds hid a draw");
    require(!visibleSpan(nullptr, 0, m).count, "Empty range emitted a draw");
}

#ifdef DAO_VISIBILITY_PACKS
struct Probe final : Renderer {
    std::vector<Vertex> vertices;
    std::vector<std::uint16_t> indices;
    std::vector<Mesh> meshes;
    std::vector<std::vector<Bounds>> ranges;
    std::vector<std::vector<Bounds>> reordered;
    std::vector<unsigned> offsets;
    std::vector<Index> opaque;
    unsigned changed = 0;
    unsigned triangles = 0, removed = 0, draws = 0, skipped = 0;

    void upload(const Upload &u) override
    {
        vertices.assign(u.vertices, u.vertices+u.header.vertices);
        indices.assign(u.indices, u.indices+u.header.indices);
        meshes.assign(u.meshes, u.meshes+u.header.meshes);
        ranges.resize(meshes.size());
        reordered.resize(meshes.size());
        offsets.resize(meshes.size());
        IndexOrder order;
        for (unsigned i = 0; i < meshes.size(); ++i) {
            const auto &m = meshes[i];
            if (!useBounds(m)) continue;
            appendBounds(ranges[i], vertices.data()+m.firstVertex, indices.data()+m.firstIndex, m.indexCount);
            offsets[i] = unsigned(opaque.size());
            if (order.append(m, indices.data()+m.firstIndex, opaque)) {
                ++changed;
                const auto *src = opaque.data() + offsets[i];
                permutation(indices.data()+m.firstIndex, src, m.indexCount);
                require(staticWinding(m,vertices.data()+m.firstVertex,src) ==
                        staticWinding(m,vertices.data()+m.firstVertex,indices.data()+m.firstIndex),
                        "Reordered mesh changed front face");
                appendBounds(reordered[i], vertices.data()+m.firstVertex, src, m.indexCount);
            }
        }
    }
    void resize(unsigned, unsigned) override {}
    gfx::Usage usage() const override { return {}; }
    gfx::Timing render(const Frame &frame, gfx::Image *) override
    {
        for (const auto &batch : frame.batches) {
            const auto &m = meshes[batch.mesh];
            ++draws;
            triangles += m.indexCount/3;
            if (ranges[batch.mesh].empty()) continue;
            const auto clip = projection(batch.clip);
            const auto span = visibleSpan(ranges[batch.mesh].data(), m.indexCount, clip);
            verify(clip, vertices.data()+m.firstVertex, indices.data()+m.firstIndex, m.indexCount, span);
            if (!reordered[batch.mesh].empty()) {
                const auto cut = visibleSpan(reordered[batch.mesh].data(),m.indexCount,clip);
                verify(clip,vertices.data()+m.firstVertex,opaque.data()+offsets[batch.mesh],m.indexCount,cut);
            }
            removed += (m.indexCount-span.count)/3;
            skipped += !span.count;
        }
        return {};
    }
};

void replay(const char *directory, AreaId id)
{
    Probe probe;
    Scene scene(AssetPack::load(directory, id), probe);
    Frame frame;
    for (unsigned i = 0; i < graphicsSamples; ++i) {
        scene.tick(pace::input(i));
        scene.prepare(frame, width, height);
        probe.render(frame, nullptr);
    }
    std::printf("%s triangles=%u removed=%u batches=%u skipped=%u\n", areaName(id), probe.triangles,
                probe.removed, probe.draws, probe.skipped);
    std::printf("%s reorder_candidates=%u extra_bytes=%zu\n", areaName(id), probe.changed,
                probe.opaque.size()*sizeof(Index));
}
#endif
} // namespace

int main(int argc, char **argv)
{
    try {
        order();
        winding();
        ties();
        reuse();
        boundaries();
#ifdef DAO_VISIBILITY_PACKS
        if (argc == 2) {
            selectNeon(false);
            for (auto id : {AreaId::forest, AreaId::ruins, AreaId::denerim}) replay(argv[1], id);
            return 0;
        }
#else
        (void)argv;
#endif
        require(argc == 1, "Unexpected visibility test argument");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "GXM visibility check failed. %s\n", e.what());
        return 1;
    }
}
