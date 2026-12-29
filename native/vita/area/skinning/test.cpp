#include "skinning.h"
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
    std::vector<Vertex> scalar, requested;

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

    void mesh(const Vertex *bind, const Skin *weights, unsigned count, const Palette *pose, unsigned bones)
    {
        // Output already contains its own static data. Guard the last vertex.
        const Vertex empty{8,7,6,0xdeadc0de,0x5678,0x1234,65,64,63,-64};
        scalar.assign(count+1, empty);
        requested.assign(count+1, empty);
        skinning::apply(bind, weights, scalar.data(), count, pose, bones, false);
        skinning::apply(bind, weights, requested.data(), count, pose, bones, true);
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
    for (unsigned count = 1; count <= 5; ++count) comparison.mesh(vertices, weights, count, bones.data(), 3);
    const Skin last{{255,0,1,2},{255,0,0,0}};
    comparison.mesh(vertices, &last, 1, bones.data(), 256);
    auto inplace = vertices[1];
    auto expected = inplace;
    reference(inplace, last, bones.data(), expected);
    skinning::apply(&inplace, &last, &inplace, 1, bones.data(), 256, true);
    comparison.compare(inplace, expected);
    comparison.poses = 1;
    comparison.finish("synthetic");
}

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
    const auto *frames = pack.palettes.data();
    auto testPose = [&](const Palette *pose) {
        for (unsigned j = 0; j < pack.meshes.size(); ++j) {
            const auto &m = pack.meshes[j];
            if (m.firstSkin == noSkin) continue;
            const auto range = pack.bonesFor(j);
            comparison.mesh(pack.vertices.data() + m.firstVertex, pack.skins.data() + m.firstSkin,
                            m.vertexCount, pose+range.first, range.count);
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
}
#endif
} // namespace

int main(int argc, char **argv)
{
    try {
        synthetic();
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
