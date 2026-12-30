// CPU checks for the handheld upload path. No Vita runtime or assets required.
#include "layout.h"
#include "pose_copies.h"
#include "vertex_reuse.h"
#include "dynamic_lights.h"
#include "shaders/colored_none_f_gxp.h"
#include "shaders/colored_v_gxp.h"
#include "shaders/textured_alpha_none_f_gxp.h"
#include "shaders/textured_none_f_gxp.h"
#include "shaders/textured_v_gxp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
using namespace dao::vita;
using namespace dao::vita::gxm;

void require(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

void testVertexReuse()
{
    Header h;
    h.meshes = 4;
    h.vertices = 27+8+8+65536;
    Mesh meshes[]{{0,27,0,0,0,0},{27,8,0,0,0,player},{35,8,0,0,0,billboard},
                  {43,65536,0,0,0,cutout}};
    std::vector<Vertex> input(h.vertices);
    for (unsigned i = 0; i < 24; ++i) {
        auto &v = input[i];
        v.x = float(i%4);
        v.rgba = 0xff6245beu;
        v.nz = 127;
    }
    input[4].u = 3;
    input[8].nx = -39;
    input[12].rgba ^= 1;
    input[16].y = -0.f; // even signed zeros remain distinct
    for (unsigned i = 24; i < 27; ++i) input[i] = input[i-24];
    for (unsigned i = 0; i < 65536; ++i) input[i+43].x = float(i%4096);
    Upload upload{h,meshes,input.data(),nullptr,nullptr,nullptr,nullptr};
    VertexReuse layout(upload);
    const auto total = layout.build();
    require(total == 11+8+8+4096, "Unexpected compact vertex count");
    require(!layout.map(1) && !layout.map(2), "Moving mesh was remapped");
    require(layout.meshes()[1].firstVertex == 11, "Actor stream has the wrong offset");
    require(layout.map(0)[24] == 8 && layout.map(0)[26] == 10, "Scalar tail was merged");
    for (unsigned i : {0u,3u,0u}) {
        const auto &original = meshes[i], &packed = layout.meshes()[i];
        auto *src = upload.vertices+original.firstVertex;
        auto *dst = layout.vertices(i);
        auto *local = layout.map(i);
        std::vector<std::uint32_t> a(original.vertexCount), b(packed.vertexCount);
        illuminate(h,dao::gfx::identity.data(),src,original,0xff9353f0u,a.data());
        illuminate(h,dao::gfx::identity.data(),dst,packed,0xff9353f0u,b.data());
        for (unsigned j = 0; j < original.vertexCount; ++j) {
            require(local[j] < packed.vertexCount, "Index outside compact mesh");
            require(!std::memcmp(dst+local[j],src+j,sizeof(Vertex)), "Changed vertex attribute");
            require(a[j] == b[local[j]], "Changed baked lighting");
        }
    }
    meshes[1].firstVertex = 0;
    VertexReuse shared(upload);
    require(shared.build() == h.vertices && !shared.active(), "Shared range was remapped");
    meshes[1].firstVertex = 27;
    for (unsigned i = 0; i < 65536; ++i) input[i+43].x = float(i);
    const std::uint16_t first[] = {3,0,1};
    meshes[3].indexCount = 3;
    VertexReuse full(upload);
    full.build([&](unsigned){ return first; });
    require(!full.map(3) && !full.map(1) && !full.map(2), "Remapped unsupported first-use stream");
}

void testVertexFetch()
{
    // Reordering can be useful even when every attribute tuple is unique.
    // Include repeated IDs, an alternate draw order, unused vertices and
    // scalar lanes encountered before the rest of the preferred stream.
    const std::uint16_t original[] = {0,1,2, 3,4,5, 6,7,8};
    const std::uint16_t preferred[] = {6,9,5, 5,2,6, 3,0,8};
    for (unsigned size : {11u,15u}) {
        Header h;
        h.meshes = 1;
        h.vertices = size;
        const Mesh mesh{0,size,0,9,0,0};
        Vertex input[15]{};
        for (unsigned i = 0; i < size; ++i) {
            input[i].x = float(i);
            input[i].nz = std::int8_t(int(i)-5);
            input[i].rgba = 0xffffff00u+i;
        }
        if (size == 15)
            for (unsigned i = 0; i < 4; ++i) input[8+i] = input[4+i];
        const Upload upload{h,&mesh,input,original,nullptr,nullptr,nullptr};
        VertexReuse layout(upload);
        const auto count = layout.build([&](unsigned){ return preferred; });
        require(count == 11 && layout.active(), "Missing first-use layout");
        const auto *map = layout.map(0);
        require(map && map[6] == 0 && map[5] == 1 && map[2] == 2, "Unexpected fetch order");
        if (size == 15) require(map[9] == map[5], "Lost duplicate during fetch packing");
        const auto *vertices = layout.vertices(0);
        std::uint32_t before[15], after[11];
        illuminate(h,dao::gfx::identity.data(),input,mesh,0x9ac7ffabu,before);
        illuminate(h,dao::gfx::identity.data(),vertices,layout.meshes()[0],0x9ac7ffabu,after);
        for (unsigned i = 0; i < size; ++i) {
            require(map[i] < count, "Invalid first-use mapping");
            if (i >= size-3) require(map[i] == i+count-size, "Moved scalar tail");
            require(!std::memcmp(vertices+map[i],input+i,sizeof(Vertex)), "Changed first-use vertex");
            require(before[i] == after[map[i]], "Changed first-use lighting");
        }
    }
}

void testDynamicLights()
{
    DynamicLights slot;
    Vertex pose{};
    Batch actor{};
    actor.mesh = 7;
    actor.poseRevision = 3;
    actor.animated = &pose;
    actor.model = dao::gfx::identity;
    auto prop = actor;
    prop.mesh = 11;
    prop.animated = nullptr;
    prop.poseRevision = 0;
    std::uint32_t first[8]{}, second[8]{};
    auto pair = [&](bool expectActor, bool expectProp) {
        slot.begin();
        require(slot.reuse(actor,first) == expectActor, "Stale actor light stream");
        require(slot.reuse(prop,second) == expectProp, "Stale prop light stream");
        slot.finish();
    };
    pair(false,false);
    actor.model[12] += 2.f;
    prop.model[13] += .1f;
    pair(true,true);
    ++actor.poseRevision;
    prop.model[4] = .5f;
    pair(false,false);
    ++actor.mesh;
    prop.tint ^= 255;
    pair(false,false);
    actor.poseRevision = 0;
    pair(false,true);
    pair(false,true);
    actor.poseRevision = 5;
    pair(false,true);
    slot.begin();
    require(!slot.reuse(actor,second), "Moved fallback range retained its colors");
    // A failed prepare can retry the same slot before a display swap.
    pair(false,false);
    slot.begin();
    require(slot.reuse(actor,first), "Unchanged pose was relit");
    slot.finish();
    pair(true,false);
    slot.invalidate();
    pair(false,false);

    std::vector<Batch> crowd(4,actor);
    crowd[1].model[0] = -1;
    crowd[2].model[12] = 8;
    crowd[3].tint ^= 1;
    require(DynamicLights::source(crowd,2) == 0, "Duplicate heading did not share colors");
    require(DynamicLights::source(crowd,1) == 1, "Different headings shared colors");
    require(DynamicLights::source(crowd,3) == 3, "Different tints shared colors");
    crowd[2].poseRevision = 0;
    require(DynamicLights::source(crowd,2) == 2, "Transient pose shared colors");
    crowd[2] = actor;
    ++crowd[1].mesh;
    require(DynamicLights::source(crowd,2) == 2, "Search crossed a mesh boundary");
}

void testPoseCopies()
{
    PoseCopies positions;
    unsigned writes = 0, data[2] = {};
    auto bind = [&](unsigned slot, unsigned preferred, unsigned pose) {
        positions.retire(slot);
        const auto copy = positions.bind(slot,preferred,pose,[&](unsigned i) {
            data[i] = pose;
            ++writes;
        });
        require(data[copy] == pose, "Stale pose copy");
        return copy;
    };
    const auto first = bind(0,0,41);
    require(bind(1,1,41) == first && writes == 1, "Heading change recopied the pose");
    require(bind(0,0,42) != first && data[first] == 41, "Overwrote shared pose");
    // Retry the same staging slot after a later draw failed.
    require(bind(0,1,43) != first && data[first] == 41, "Retry overwrote active frame");
    require(bind(1,0,43) != first && writes == 3, "Retry lost the newest pose");
    require(bind(0,0,41) == first && writes == 3, "Unchanged older pose recopied");
    bind(1,0,0);
    bind(0,0,0);
    require(writes == 5, "Zero pose revision reused a copy");
}

void rejects(Texture texture)
{
    try {
        textureBytes(texture);
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("malformed texture accepted");
}

// Independent bit interleaving oracle for the recursive upload routine.
unsigned morton(unsigned x, unsigned y, unsigned w, unsigned h)
{
    unsigned result = 0, bit = 1;
    for (unsigned mask = 1; mask < std::max(w, h); mask <<= 1) {
        if (mask < h) {
            if (y & mask) result |= bit;
            bit <<= 1;
        }
        if (mask < w) {
            if (x & mask) result |= bit;
            bit <<= 1;
        }
    }
    return result;
}

void checkTexture(Texture t)
{
    const unsigned stride = t.format == rgba8 ? 4 : t.format == bc1 ? 8 : 16;
    std::vector<std::uint8_t> input, expected, result;
    for (unsigned i = 0; i < t.levels; ++i) {
        const unsigned shift = i + (t.format == rgba8 ? 0 : 2);
        const auto w = std::max(t.width >> shift, 1u);
        const auto h = std::max(t.height >> shift, 1u);
        const auto start = input.size();
        expected.resize(start + w*h*stride);
        for (unsigned y = 0; y < h; ++y) {
            for (unsigned x = 0; x < w; ++x) {
                const auto pos = start + stride * morton(x, y, w, h);
                for (unsigned k = 0; k < stride; ++k) {
                    const auto b = std::uint8_t(x*71 + y*19 + i*5 + k*11);
                    input.push_back(b);
                    expected[pos + k] = b;
                }
            }
        }
    }
    t.bytes = input.size();
    result.resize(input.size() + 16, 0xa5);
    swizzle(t, input.data(), result.data());
    expected.resize(result.size(), 0xa5);
    require(result == expected, "GXM mip ordering or block layout");
    --t.bytes;
    rejects(t);
}

void testTextures()
{
    for (unsigned format : {rgba8, bc1, bc3}) {
        checkTexture({1, 1, format, 1, 0, 0});
        checkTexture({64, 64, format, 7, 0, 0});
        checkTexture({256, 16, format, 9, 0, 0});
        checkTexture({8, 128, format, 6, 0, 0});
        checkTexture({2, 8, format, 4, 0, 0});
    }
    rejects({1, 1, rgba8, 2, 0, 8});
    rejects({0, 1, rgba8, 1, 0, 0});
    rejects({9, 1, rgba8, 1, 0, 36});
    rejects({8, 8, 2, 1, 0, 256});
    rejects({8, 8, bc3, 0, 0, 0});
}

void testLighting()
{
    Header h;
    h.sun[0] = 0;
    h.sun[1] = 0;
    h.sun[2] = 2;
    std::fill_n(h.ambient, 3, .2f);
    std::fill_n(h.direct, 3, .6f);
    Vertex v[2]{};
    v[0].rgba = v[1].rgba = 0xffffffffu;
    v[0].nz = 127;
    v[1].nz = -127;
    Mesh mesh{};
    mesh.vertexCount = 2;
    std::uint32_t out[2]{};
    auto model = dao::gfx::identity;
    illuminate(h, model.data(), v, mesh, 0xffffffffu, out);
    require(out[0] == 0xffd4d4d4 && out[1] == 0xff212121, "front and back lighting");
    illuminate(h, model.data(), v, mesh, 0x80804020u, out);
    require(out[0] == 0x806a351b, "instance tint and lighting");
    model[10] = -2;
    illuminate(h, model.data(), v, mesh, 0xffffffffu, out);
    require(out[0] == 0xff212121 && out[1] == 0xffd4d4d4, "mirrored instance light");
    mesh.flags = unlit;
    v[0].rgba = v[1].rgba = 0x803377aa;
    illuminate(h, model.data(), v, mesh, 0x80808080u, out);
    require(out[0] == 0x401a3c55 && out[1] == out[0], "unlit color and alpha modulation");
}

// Both supplied vertex shaders use mul(mvp_matrix, float4(in_pos, 1)).
void checkPosition(const dao::gfx::Matrix &m, float w, float h, float x, float y, float z,
                   float screenX, float screenY, float windowDepth)
{
    float clip[4];
    for (unsigned i = 0; i < 4; ++i)
        clip[i] = x*m[4*i] + y*m[4*i+1] + z*m[4*i+2] + m[4*i+3];
    require(clip[3] > 0 && std::abs(clip[2]) <= clip[3], "GXM depth clip");
    const float xPixel = w * (.5f + .5f * clip[0] / clip[3]);
    const float yPixel = h * (.5f - .5f * clip[1] / clip[3]);
    const float zBuffer = .5f + .5f * clip[2] / clip[3];
    require(std::abs(xPixel - screenX) < .0002f && std::abs(yPixel - screenY) < .0002f,
            "GXM window coordinates");
    require(std::abs(zBuffer - windowDepth) < .000001f, "GXM window depth");
}

void testProjection()
{
    // A shifted frustum with near = 1, far = 2 and homogeneous w = z.
    const auto perspective = projection({1,0,0,0, 0,-.5f,0,0, .25f,-.5f,2,1, 0,0,-2,0});
    for (float scale : {1.f, .75f, .5f}) {
        const float w = width * scale, h = height * scale;
        checkPosition(perspective, w, h, -1.25f, 1, 1, 0, 0, 0);
        checkPosition(perspective, w, h, 1.5f, -6, 2, w, h, 1);
        checkPosition(perspective, w, h, .375f, -1.5f, 1.5f, .75f*w, .5f*h, 2.f/3.f);
    }
    const auto ui = pixels();
    checkPosition(ui, width, height, 0, 0, 1, 0, 0, 1);
    checkPosition(ui, width, height, width, height, 1, width, height, 1);
    checkPosition(ui, width, height, .5f, height-.5f, 0, .5f, height-.5f, .5f);
}

template<std::size_t N>
void shader(const unsigned char (&data)[N], std::uint32_t expected)
{
    require(N >= 12 && !std::memcmp(data, "GXP", 4), "missing GXP header");
    const auto bytes = data[8] | (unsigned(data[9]) << 8) | (unsigned(data[10]) << 16) |
                       (unsigned(data[11]) << 24);
    require(bytes <= N && N - bytes < 4, "truncated GXP program");
    require(reinterpret_cast<std::uintptr_t>(data) % 16 == 0, "GXP alignment");
    std::uint32_t hash = 2166136261u;
    for (auto b : data) hash = (hash ^ b) * 16777619u;
    require(hash == expected, "GXP byte stream changed");
}
} // namespace

int main()
{
    try {
        testTextures();
        testLighting();
        testProjection();
        testPoseCopies();
        testVertexReuse();
        testVertexFetch();
        testDynamicLights();
        shader(colored_v_gxp, 0x5586f852u);
        shader(colored_none_f_gxp, 0x7a253792u);
        shader(textured_v_gxp, 0xc7b6c20du);
        shader(textured_none_f_gxp, 0xcbf98a5fu);
        shader(textured_alpha_none_f_gxp, 0x030b1d59u);
        std::puts("GXM layout checks passed");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "GXM layout check failed. %s\n", error.what());
        return 1;
    }
}
