#include "skinning.h"
#ifdef DAO_AREA_PARALLEL_SKINNING
#include "pair.h"
#endif
#ifdef DAO_SKINNING_PACKS
#include "../assets.h"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using namespace dao::vita;

void check(bool ok, const char *reason)
{
    if (!ok) throw std::runtime_error(reason);
}

// Independent copy of the original Scene::animate arithmetic.
void reference(const Vertex &v, const Skin &s, const Palette *bones, Vertex &out)
{
    float p[3]{}, n[3]{};
    for (unsigned w = 0; w < 4; ++w) {
        if (!s.weight[w]) continue;
        const float weight = s.weight[w] * (1.f / 255);
        const auto *m = bones[s.bone[w]].m;
        for (unsigned i = 0; i < 3; ++i, m += 4) {
            p[i] += weight * (v.x*m[0] + v.y*m[1] + v.z*m[2] + m[3]);
            n[i] += weight * (v.nx*m[0] + v.ny*m[1] + v.nz*m[2]);
        }
    }
    out.x = p[0];
    out.y = p[1];
    out.z = p[2];
    const float scale = 127.f / std::max(.001f, std::sqrt(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]));
    auto quantize = [scale](float x) { return std::int8_t(std::clamp(x*scale, -127.f, 127.f)); };
    out.nx = quantize(n[0]);
    out.ny = quantize(n[1]);
    out.nz = quantize(n[2]);
}

struct Comparison {
    std::size_t poses = 0, vertices = 0, rigid = 0, mismatches = 0;
    float positionError = 0;
    int normalError = 0;
    std::vector<Vertex> scalar, requested, mapped;

    void compare(const Vertex &actual, const Vertex &expected)
    {
        check(actual.rgba == expected.rgba && actual.u == expected.u && actual.v == expected.v &&
              actual.nw == expected.nw, "Modified static vertex data");
        check(std::isfinite(actual.x) && std::isfinite(actual.y) && std::isfinite(actual.z), "Non-finite vertex");
        positionError = std::max({positionError, std::abs(actual.x-expected.x),
                                  std::abs(actual.y-expected.y), std::abs(actual.z-expected.z)});
        normalError = std::max({normalError, std::abs(actual.nx-expected.nx),
                                std::abs(actual.ny-expected.ny), std::abs(actual.nz-expected.nz)});
        mismatches += std::memcmp(&actual, &expected, sizeof(Vertex)) != 0;
    }

    void mesh(const Vertex *bind, const Skin *weights, unsigned count, const Palette *pose, unsigned bones,
              const skinning::BindPose *plan = nullptr)
    {
        // Output already contains its own static data. Guard the last vertex.
        const Vertex empty{8,7,6,0xdeadc0de,0x5678,0x1234,65,64,63,-64};
        scalar.assign(count+1, empty);
        requested.assign(count+1, empty);
        skinning::apply(bind, weights, scalar.data(), count, pose, bones, false);
        skinning::apply(bind, weights, requested.data(), count, pose, bones, true);
        if (plan) {
            mapped.assign(count+1, empty);
            plan->update(mapped.data(), pose, bones, true);
            check(!std::memcmp(mapped.data(), requested.data(), (count+1) * sizeof(Vertex)),
                  "Compiled bind pose differed from the full vertex stream");
        }
        for (unsigned i = 0; i < count; ++i) {
            auto expected = empty;
            reference(bind[i], weights[i], pose, expected);
            compare(scalar[i], expected);
            compare(requested[i], expected);
            rigid += weights[i].weight[0] == 255;
        }
        compare(scalar[count], empty);
        compare(requested[count], empty);
        vertices += count;
    }

    void finish(const char *name) const
    {
        std::printf("%s poses=%zu vertices=%zu rigid=%zu weighted=%zu position_error=%.9g "
                    "normal_error=%d mismatches=%zu\n",
                    name, poses, vertices, rigid, vertices-rigid, double(positionError), normalError, mismatches);
        check(vertices && !mismatches, "Skinning differed from the original vertex bytes");
    }
};

#ifdef DAO_AREA_WALK_CACHE_MIB
void checkWalk(const Vertex *vertices, const Skin *weights, unsigned count, const Palette *poses,
               unsigned frames, unsigned stride, unsigned bones)
{
    if (frames<2) return;
    skinning::WalkCache cache;
    const auto budget = std::size_t((count+3)/4)*frames*sizeof(skinning::detail::WalkBlock);
    check(!cache.build(vertices,weights,count,poses,frames,stride,bones,budget-1) &&
          !cache.size() && !cache.sample(nullptr,{},true),"Exceeded the walk cache budget");
    check(cache.build(vertices,weights,count,poses,frames,stride,bones,budget)==budget &&
          cache.bytes()==budget && cache.size()==count,"Failed to compile a walk");
    check(!cache.sample(nullptr,{1,frames,0,1},true),"Accepted an out-of-range walk key");
    const Vertex guard{8,7,6,0xdeadc0de,0x5678,0x1234,65,64,63,-64};
    std::vector<Vertex> output(count+1,guard);
    std::vector<Palette> palette(bones);
    Comparison result;
    for (unsigned a=1; a<frames; ++a) {
        const unsigned b = a+1<frames ? a+1 : 1;
        for (float t : {0.f,.375f,.875f}) {
            const float blend = t==.375f ? .4375f : 1.f;
            for (unsigned k=0; k<bones; ++k) for (int j=0; j<12; ++j) {
                const float rest = poses[k].m[j], u = poses[a*stride+k].m[j], v = poses[b*stride+k].m[j];
                palette[k].m[j] = rest+blend*(u+t*(v-u)-rest);
            }
            for (bool neon : {false,true}) {
                check(cache.sample(output.data(),{a,b,t,blend},neon),"Missing walk phase");
                for (unsigned i=0; i<count; ++i) {
                    auto expected = guard;
                    reference(vertices[i],weights[i],palette.data(),expected);
                    result.compare(output[i],expected);
                }
                check(!std::memcmp(&output.back(),&guard,sizeof(guard)),"Walk overran the output mesh");
            }
        }
    }
    // Moving the weighted sum before interpolation changes rounding at
    // very low bits. Normals are quantized only after the final blend.
    check(result.positionError<=.00001f && result.normalError<=1,"Walk diverged from palette skinning");
    check(!cache.build(vertices,weights,count,poses,frames,stride,bones,0) && !cache.bytes(),
          "Failed rebuild retained old walk data");
}
#endif

void synthetic()
{
    skinning::apply(nullptr, nullptr, nullptr, 0, nullptr, 0, true);
    std::array<Palette, 256> bones{};
    bones[0] = {{1,0,0,0, 0,1,0,0, 0,0,1,0}};
    bones[1] = {{0,-1,0,2, 1,0,0,-3, 0,0,1,4}};
    bones[2] = {{.6f,0,.8f,-3, 0,1,0,1, -.8f,0,.6f,0}};
    bones[255] = bones[2];
    Vertex vertices[] = {
        {-0.f,0,1,0xffffffff,0,0,-128,0,0,8},
        {1,-3,2,8,1,1,0,0,0,27},
        {1.4f,1.9f,-.1f,32,0,0,-123,65,33,42},
        {-2.1f,.1f,0,45,0,0,127,127,-128,9},
        {0,1,3,16,0,1,0,0,127,8}
    };
    const Skin weights[] = {
        {{0,255,255,255},{255,0,0,0}},
        {{1,0,2,0},{127,128,0,0}},
        {{0,1,2,1},{64,63,63,65}},
        {{1,255,2,0},{64,0,64,127}},
        {{255,255,255,2},{0,0,0,255}}
    };
    Comparison comparison;
    skinning::BindPose plan;
    for (unsigned count = 1; count <= 5; ++count) {
        plan.assign(vertices, weights, count);
        comparison.mesh(vertices, weights, count, bones.data(), 3, &plan);
    }
    check(plan.weightedBones() == 3, "Zero-weight bones entered the sparse palette");
    const Skin last{{255,0,1,2},{255,0,0,0}};
    {
        auto temporary = last;
        plan.assign(vertices, &temporary, 1);
    }
    check(plan.weightedBones() == 1, "A rigid vertex used more than one bone");
    comparison.mesh(vertices, &last, 1, bones.data(), 256, &plan);
    std::array<Vertex,256> all;
    std::array<Skin,256> allWeights{};
    for (unsigned i = 0; i < allWeights.size(); ++i) {
        all[i] = vertices[i%5];
        allWeights[i].bone[i%4] = std::uint8_t(i);
        allWeights[i].weight[i%4] = 255;
    }
    plan.assign(all.data(), allWeights.data(), 256);
    check(plan.weightedBones() == 256, "Palette count overflow");
    comparison.mesh(all.data(), allWeights.data(), 256, bones.data(), 256, &plan);
    auto inplace = vertices[1];
    auto expected = inplace;
    reference(inplace, last, bones.data(), expected);
    skinning::apply(&inplace, &last, &inplace, 1, bones.data(), 256, true);
    comparison.compare(inplace, expected);
    comparison.poses = 1;
    comparison.finish("synthetic");
#ifdef DAO_AREA_WALK_CACHE_MIB
    const Palette keys[]{bones[0],bones[1],bones[2],{},
                         bones[1],bones[2],bones[0],{},
                         bones[2],bones[0],bones[1],{}};
    for (unsigned count=1; count<=5; ++count) checkWalk(vertices,weights,count,keys,3,4,3);
#endif
}

void weightLanes()
{
    // Exhaust every byte weight in every lane, including sparse and rigid
    // influences. Nontrivial transforms exercise rounding and byte stores.
    const std::array<Palette,4> bones{{
        {{1,0,0,17, 0,.375f,0,-3, 0,0,1,4}},
        {{.75f,.5f,.25f,3, 0,.125f,-1,9, 1,-1,-.625f,0}},
        {{-.5f,1,0,1, 2,-.25f,1,0, 0,0,-1,5}},
        {{0,.0625f,0,.5f, -1,0,0,-2, 0,-.9375f,0,2}}
    }};
    std::vector<Vertex> input;
    std::vector<Skin> skins;
    for (unsigned weight = 0; weight < 256; ++weight) {
        for (unsigned lane = 0; lane < 4; ++lane) {
            for (unsigned split : {1u, 3u}) {
                const auto remainder = 255-weight;
                Skin s{{0,1,2,3},{}};
                s.weight[lane] = std::uint8_t(weight);
                s.weight[(lane+1)%4] = std::uint8_t(remainder/split);
                s.weight[(lane+2)%4] = std::uint8_t((remainder - remainder/split)/2);
                s.weight[(lane+3)%4] = std::uint8_t(remainder - remainder/split - s.weight[(lane+2)%4]);
                const auto x = int(weight)-127;
                input.push_back({x*.13f, x*-.027f, lane*.25f, 0xafff5500u | weight,
                                 std::uint16_t(weight), std::uint16_t(lane),
                                 std::int8_t(x-1), std::int8_t(127-int(weight)), std::int8_t(lane*21), -3});
                skins.push_back(s);
            }
        }
    }
    Comparison comparison;
    comparison.mesh(input.data(), skins.data(), unsigned(input.size()), bones.data(), unsigned(bones.size()));
    auto inplace = input;
    skinning::apply(inplace.data(), skins.data(), inplace.data(), unsigned(input.size()),
                    bones.data(), unsigned(bones.size()), true);
    for (unsigned i = 0; i < input.size(); ++i) {
        auto expected = input[i];
        reference(input[i], skins[i], bones.data(), expected);
        comparison.compare(inplace[i], expected);
    }
    comparison.poses = 1;
    comparison.finish("weight lanes");
}

void seams()
{
    skinning::BindPose plan;
    plan.assign(nullptr, nullptr, 0);
    check(plan.empty(), "Empty bind pose was retained");

    const Palette pose[] = {{{1,0,0,0, 0,1,0,0, 0,0,1,0}},
                            {{0,1,0,2, -1,0,0,1, 0,0,1,-3}}};
    constexpr unsigned count = 65536; // Includes the last valid 16-bit index.
    std::vector<Vertex> bind(count, Vertex{0,1,-2,0,0,0,28,17,64,0});
    std::vector<Skin> weights(count, Skin{{0,1,0,0},{42,213,0,0}});
    for (unsigned i = 0; i < count; ++i) {
        auto &v = bind[i];
        v.u = std::uint16_t(i);
        v.v = std::uint16_t(~i);
        v.rgba = i * 50021u;
        v.nw = std::int8_t(i%127);
        switch (i % 11) {
        case 2: v.x = -0.f; break;
        case 5: ++v.nz; break;
        case 7: weights[i].bone[0] = 1; break;
        case 9: weights[i].weight[0]++; weights[i].weight[1]--; break;
        default: break;
        }
    }
    bind.back().y = -10;
    plan.assign(bind.data(), weights.data(), count);
    check(plan.transforms() == 6, "Bind pose ignored animation data or kept a redundant seam");
    for (bool neon : {false,true}) {
        auto result = bind;
        result.push_back({});
        auto expected = result;
        for (unsigned i = 0; i < count; ++i) reference(bind[i], weights[i], pose, expected[i]);
        plan.update(result.data(), pose, 2, neon);
        check(!std::memcmp(result.data(), expected.data(), result.size() * sizeof(Vertex)),
              "Changing a seam changed its static attributes or another vertex");
    }
    plan.assign(bind.data(), weights.data(), 1);
    check(plan.transforms() == 1, "Rebuilding a bind pose retained an old map");
    Comparison comparison;
    comparison.mesh(bind.data(), weights.data(), 1, pose, 2, &plan);
    comparison.poses = 1;
    comparison.finish("rebuilt");
}

#ifdef DAO_AREA_PARALLEL_SKINNING
void paired()
{
    using skinning::Pair;
    check(!Pair::create({}), "Empty party started a thread");
    std::vector<Vertex> bind(129);
    std::vector<Skin> weights(bind.size());
    for (unsigned i = 0; i < bind.size(); ++i) {
        bind[i] = {float(i%17), .25f, -2, i, std::uint16_t(i), 0, 17, -34, 108, 64};
        weights[i] = {{0,1,0,0},{38,217,0,0}};
    }
    skinning::BindPose plan;
    plan.assign(bind.data(),weights.data(),unsigned(bind.size()));
    std::array<std::vector<Vertex>,5> results;
    std::array<std::uint32_t,5> revisions{};
    std::vector<Pair::Part> parts;
    for (unsigned i = 0; i < results.size(); ++i) {
        results[i] = bind;
        parts.push_back({&plan, results[i].data(), &revisions[i]});
    }
    check(!Pair::create({parts.front()}), "Single part started a thread");
    Palette pose[] = {{{1,0,0,0, 0,1,0,0, 0,0,1,0}},
                      {{0,1,0,2, -1,0,0,1, 0,0,1,-3}}};
    for (unsigned trial = 0; trial < 4; ++trial) {
        auto pair = Pair::create(parts);
        check(bool(pair), "Unable to start the party worker");
        revisions.fill(~0u);
        auto expected = bind;
        for (unsigned tick = 1; tick <= 512; ++tick) {
            pose[1].m[3] = 1.f/tick;
            pose[0].m[4] = float(tick)/256;
            pair->update(pose, 2, tick % 2);
            skinning::apply(bind.data(),weights.data(),expected.data(),unsigned(bind.size()),pose,2,false);
            for (unsigned i = 0; i < results.size(); ++i) {
                check(revisions[i] == tick, "A party mesh was not updated exactly once");
                check(!std::memcmp(results[i].data(),expected.data(),bind.size()*sizeof(Vertex)),
                      "Parallel pose did not finish before presentation");
            }
        }
    }
}
#endif

#ifdef DAO_SKINNING_PACKS
void animation(const char *directory, AreaId area)
{
    const auto pack = AssetPack::load(directory, area);
    const auto &h = pack.header;
    if (!h.skins) {
        std::printf("%s has no animated mesh\n", areaName(area));
        return;
    }
    Comparison comparison;
    std::vector<Palette> blended(h.bones);
    std::vector<skinning::BindPose> plans(pack.meshes.size());
    unsigned transforms = 0, used = 0, full = 0;
    std::size_t bytes = 0;
    for (unsigned j = 0; j < pack.meshes.size(); ++j) {
        const auto &m = pack.meshes[j];
        if (m.firstSkin == noSkin) continue;
        plans[j].assign(pack.vertices.data() + m.firstVertex, pack.skins.data() + m.firstSkin, m.vertexCount);
#ifdef DAO_AREA_WALK_CACHE_MIB
        if (!pack.population.count || j<pack.population.residents[0].actor.firstMesh)
            checkWalk(pack.vertices.data()+m.firstVertex,pack.skins.data()+m.firstSkin,m.vertexCount,
                      pack.palettes.data(),h.frames,h.bones,pack.partyBones());
#endif
        transforms += plans[j].transforms();
        used += plans[j].weightedBones();
        full += pack.bonesFor(j).count;
        bytes += plans[j].storageBytes();
    }
    const auto *frames = pack.palettes.data();
    auto testPose = [&](const Palette *pose) {
        for (unsigned j = 0; j < pack.meshes.size(); ++j) {
            const auto &m = pack.meshes[j];
            if (m.firstSkin == noSkin) continue;
            const auto range = pack.bonesFor(j);
            comparison.mesh(pack.vertices.data() + m.firstVertex, pack.skins.data() + m.firstSkin,
                            m.vertexCount, pose+range.first, range.count, &plans[j]);
        }
        ++comparison.poses;
    };
    testPose(frames);
    for (unsigned f = 1; f < h.frames; ++f) {
        const auto *u = frames + f*h.bones;
        const auto *v = frames + (f+1 == h.frames ? 1 : f+1)*h.bones;
        testPose(u);
        for (float t : {0.f, .375f, .875f}) {
            const float blend = t == .375f ? .4375f : 1.f;
            for (unsigned k = 0; k < h.bones; ++k)
                for (int j = 0; j < 12; ++j) {
                    const float rest = frames[k].m[j];
                    blended[k].m[j] = rest + blend * (u[k].m[j] + t*(v[k].m[j]-u[k].m[j]) - rest);
                }
            testPose(blended.data());
        }
    }
    comparison.finish(areaName(area));
    std::printf("%s transforms_per_pose=%u active_bones=%u/%u bind_bytes=%zu\n",
                areaName(area), transforms, used, full, bytes);
}
#endif
} // namespace

int main(int argc, char **argv)
{
    try {
        synthetic();
        weightLanes();
        seams();
#ifdef DAO_AREA_PARALLEL_SKINNING
        paired();
#endif
#ifdef DAO_SKINNING_PACKS
        if (argc == 2) {
            for (auto area : {AreaId::forest, AreaId::ruins, AreaId::denerim}) animation(argv[1], area);
            return 0;
        }
#else
        (void)argv;
#endif
        check(argc == 1, "Unexpected skinning test argument");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Skinning test failed: %s\n", e.what());
        return 1;
    }
}
