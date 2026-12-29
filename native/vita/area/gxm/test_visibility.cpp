#include "visibility.h"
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
    unsigned triangles = 0, removed = 0, draws = 0, skipped = 0;

    void upload(const Upload &u) override
    {
        vertices.assign(u.vertices, u.vertices+u.header.vertices);
        indices.assign(u.indices, u.indices+u.header.indices);
        meshes.assign(u.meshes, u.meshes+u.header.meshes);
        ranges.resize(meshes.size());
        for (unsigned i = 0; i < meshes.size(); ++i) {
            const auto &m = meshes[i];
            if (!useBounds(m)) continue;
            appendBounds(ranges[i], vertices.data()+m.firstVertex, indices.data()+m.firstIndex, m.indexCount);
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
}
#endif
} // namespace

int main(int argc, char **argv)
{
    try {
        order();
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
