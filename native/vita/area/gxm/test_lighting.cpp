// Compare the public upload path against the original scalar lighting math.
#include "layout.h"
#include "light_streams.h"
#ifdef DAO_LIGHTING_PACKS
#include "../assets.h"
#include "../skinning/skinning.h"
#include "vertex_reuse.h"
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
using Color = std::uint32_t;

void check(bool condition, const char *message)
{
    if (!condition) throw std::runtime_error(message);
}

Color reference(const Header &h, const float *m, const Vertex &v, unsigned flags, Color tint)
{
    // Evaluate the cofactor matrix directly, independently of the shared
    // per-mesh setup, and preserve the scalar operation order.
    float n[3]{}, determinant = 0;
    for (unsigned row = 0; row < 3; ++row) {
        const unsigned j = (row+1)%3, k = (row+2)%3;
        const float x = m[4+j]*m[8+k] - m[4+k]*m[8+j];
        const float y = m[8+j]*m[k] - m[8+k]*m[j];
        const float z = m[j]*m[4+k] - m[k]*m[4+j];
        determinant += x*m[row];
        n[row] = x*v.nx + y*v.ny + z*v.nz;
    }
    const auto dot = [](const float *a, const float *b) {
        return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
    };
    const float squared = dot(n, n), sunSquared = dot(h.sun, h.sun);
    const float scale = squared > 0 ? (determinant < 0 ? -1.f : 1.f)/std::sqrt(squared) : 0;
    const float sunScale = sunSquared > 0 ? 1.f/std::sqrt(sunSquared) : 0;
    const float direct = std::max(0.f, dot(h.sun, n)*scale*sunScale);
    const float ambient = .9f + .25f*n[2]*scale;
    Color result = (((v.rgba >> 24)*(tint >> 24) + 127)/255) << 24;
    for (unsigned k = 0; k < 3; ++k) {
        const float light = flags & unlit ? 1 : ambient*h.ambient[k] + direct*h.direct[k];
        const float color = ((v.rgba >> (8*k)) & 255) * (((tint >> (8*k)) & 255)/255.f);
        result |= Color(std::clamp(light*color + .5f, 0.f, 255.f)) << (8*k);
    }
    return result;
}

struct Comparison {
    std::size_t vertices = 0, differing = 0;
    int peak = 0;
    std::vector<Color> output;
    std::vector<gxm::TexturedVertex> packed;
    std::vector<gxm::LightInput> inputs;
    std::vector<Color> relit;

    void run(const Header &h, const float *model, const Vertex *v, const Mesh &mesh, Color tint)
    {
        output.assign(mesh.vertexCount + 2, 0x5ac381c9);
        gxm::illuminate(h, model, v, mesh, tint, output.data() + 1);
        check(output.front() == 0x5ac381c9 && output.back() == 0x5ac381c9, "Lighting output overrun");
        const gxm::TexturedVertex guard{3, 2, 1, 0x3412u, 0x89abu};
        packed.assign(mesh.vertexCount + 2, guard);
        inputs.resize(mesh.vertexCount);
        relit.resize(mesh.vertexCount);
        gxm::packVertices(packed.data() + 1, v, mesh.vertexCount);
        check(!std::memcmp(&packed.front(), &guard, sizeof guard) &&
              !std::memcmp(&packed.back(), &guard, sizeof guard), "Packed vertex overrun");
        for (unsigned i = 0; i < mesh.vertexCount; ++i) {
            const auto &p = packed[i+1];
            const auto &input = v[i];
            check(!std::memcmp(&p.x, &input.x, 12) && p.u == input.u && p.v == input.v,
                  "Position or texture coordinates changed");
            inputs[i] = {input.rgba, input.nx, input.ny, input.nz, input.nw};
        }
        gxm::relight(h, model, inputs.data(), mesh, tint, relit.data());
        for (unsigned i = 0; i < mesh.vertexCount; ++i) {
            const Color expected = reference(h, model, v[i], mesh.flags, tint);
            const Color actual = output[i+1];
            check(relit[i] == expected, "Cached material relighting differs from scalar");
            ++vertices;
            differing += actual != expected;
            check((actual >> 24) == (expected >> 24), "Alpha mismatch");
            if (mesh.flags & unlit) check(expected == actual, "Unlit color mismatch");
            for (unsigned k = 0; k < 24; k += 8) {
                int error = int((expected >> k) & 255) - int((actual >> k) & 255);
                peak = std::max(peak, std::abs(error));
            }
        }
    }

    void finish(const char *name) const
    {
        std::printf("%s vertices=%zu differing=%zu max_rgb_error=%d alpha_error=0\n",
                    name, vertices, differing, peak);
        check(vertices && peak <= 1, "RGB error exceeded one byte value");
    }
};

void streams()
{
    Header h;
    h.meshes = 4;
    h.instances = 12;
    Mesh meshes[4]{};
    for (auto &m : meshes) m.vertexCount = 8;
    meshes[1].flags = unlit;
    meshes[2].flags = billboard;
    meshes[3].flags = player;
    Instance objects[12]{};
    for (unsigned i = 0; i < h.instances; ++i) {
        auto &object = objects[i];
        std::copy_n(dao::gfx::identity.data(),16,object.model);
        object.model[12] = float(i);
        object.mesh = i%4;
    }
    objects[4].model[4] = .25f; // shear
    objects[5].model[0] = -1;  // ignored by unlit
    objects[9].tint = 0xfeffffffu;
    Upload data{h,meshes,nullptr,nullptr,nullptr,nullptr,objects};
    const gxm::LightStreams plan(data);
    check(plan.baked == 32 && plan.moving == 24, "Static light allocation size");
    check(plan.source == std::vector<unsigned>({0,1,2,3,4,1,6,7,0,9,10,11}), "Unsafe light sharing");
    objects[1].mesh = h.meshes;
    bool rejected = false;
    try { gxm::LightStreams invalid(data); }
    catch (const std::runtime_error &) { rejected = true; }
    check(rejected, "Unknown instance mesh accepted");
}

void synthetic()
{
    Comparison comparison;
    const auto identity = dao::gfx::identity;
    Header h;
    Mesh mesh{};
    for (unsigned bad : {0u, 65537u}) {
        bool rejected = false;
        mesh.vertexCount = bad;
        try { gxm::illuminate(h, identity.data(), nullptr, mesh, 0, nullptr); }
        catch (const std::runtime_error &) { rejected = true; }
        check(rejected, "Invalid vertex count accepted");
    }
    std::array<Vertex, 256> vertices{};
    for (int i = 0; i < 256; ++i) {
        auto &v = vertices[i];
        v.x = i * -.375f;
        v.y = i * .125f;
        v.z = i * 3.5f;
        v.u = std::uint16_t(i*37);
        v.v = std::uint16_t(65535-i*73);
        v.nx = std::int8_t(i-128);
        v.ny = std::int8_t(i*23%256-128);
        v.nz = std::int8_t(i*199%256-128);
        v.nw = 127;
        v.rgba = 0x01010101u * unsigned(i);
    }
    vertices[3].nx = vertices[3].ny = vertices[3].nz = 0;
    // Exhaustive byte products for unlit RGBA and lit alpha.
    mesh.vertexCount = vertices.size();
    for (unsigned tint = 0; tint < 256; ++tint) {
        for (auto flags : {0u, unsigned(unlit)}) {
            mesh.flags = flags;
            comparison.run(h, identity.data(), vertices.data(), mesh, tint*0x01010101u);
        }
    }
    std::fill_n(h.sun, 3, 0.f);
    mesh.flags = player;
    comparison.run(h, identity.data(), vertices.data(), mesh, 0xffffffffu);
    h = {};
    h.direct[0] = -1.5f;
    h.ambient[1] = 2;
    const dao::gfx::Matrix mirror{-.1f,3,0,0, 4,.2f,0,0, 0,0,.125f,0, 0,0,0,1};
    const dao::gfx::Matrix skew{-1,1,.5f,0, 2,3,.001f,0, -.25f,2,5,0, 1,2,3,1};
    for (unsigned white : {0u, 7u, 256u}) {
        for (unsigned i = 0; i < white; ++i) vertices[i].rgba = 0xffffffffu;
        for (const auto &m : {identity, mirror, skew, dao::gfx::Matrix{}}) {
            for (unsigned count : {1u,2u,3u,4u,5u,6u,7u,8u,9u,127u,255u,256u}) {
                mesh.vertexCount = count;
                comparison.run(h, m.data(), vertices.data(), mesh, 0x9a57bdc9u);
            }
        }
    }
    // NEON normally flushes tiny squared lengths to zero. A very small
    // scale must still preserve the light direction when scalar VFP can.
    auto tiny = identity;
    tiny[0] = tiny[5] = tiny[10] = 0x1p-36f;
    comparison.run(Header{}, tiny.data(), vertices.data(), mesh, 0xffffffffu);
    h = {};
    h.sun[0] = h.sun[1] = h.sun[2] = 0x1p-68f;
    comparison.run(h, identity.data(), vertices.data(), mesh, 0xff812542u);
    comparison.finish("synthetic");
}

#ifdef DAO_LIGHTING_PACKS
void area(const char *directory, AreaId id)
{
    const auto assets = AssetPack::load(directory, id);
    const Header &h = assets.header;
    const Upload upload = assets.upload();
    const gxm::LightStreams streams(upload);
    gxm::VertexReuse merged(upload), firstUse(upload);
    const auto count = firstUse.build([&](unsigned i){ return upload.indices+upload.meshes[i].firstIndex; });
    check(count == merged.build(), "First-use packing changed vertex storage size");
    std::uint64_t saved = 0;
    std::vector<Color> shared;
    Comparison staticColors, movingColors;
    std::vector<Vertex> pose;
    for (const Instance &instance : assets.instances) {
        const Mesh &m = assets.meshes[instance.mesh];
        const auto *bind = assets.vertices.data() + m.firstVertex;
        if (m.firstSkin == noSkin) {
            staticColors.run(h, instance.model, bind, m, instance.tint);
            for (auto *layout : {&merged,&firstUse}) {
                const auto *ids = layout->map(instance.mesh);
                if (!ids) continue;
                const auto &packed = layout->meshes()[instance.mesh];
                const auto *vertices = layout->vertices(instance.mesh);
                shared.resize(packed.vertexCount);
                gxm::illuminate(h,instance.model,vertices,packed,instance.tint,shared.data());
                for (unsigned k = 0; k < m.vertexCount; ++k) {
                    check(ids[k] < packed.vertexCount, "Packed vertex outside mesh");
                    check(!std::memcmp(bind+k,vertices+ids[k],sizeof(Vertex)), "Changed packed vertex");
                    check(shared[ids[k]] == staticColors.output[k+1], "Changed packed lighting");
                }
            }
            const auto index = unsigned(&instance-assets.instances.data());
            const auto owner = streams.source[index];
            if (owner != index) {
                check(owner < index && !(m.flags & (billboard | player)), "Invalid baked stream reference");
                const auto &other = assets.instances[owner];
                check(other.mesh == instance.mesh, "Different meshes share colors");
                shared.resize(m.vertexCount);
                gxm::illuminate(h, other.model, bind, m, other.tint, shared.data());
                check(std::equal(shared.begin(),shared.end(),staticColors.output.begin()+1), "Changed baked colors");
                saved += m.vertexCount;
            }
            continue;
        }
        const auto bones = assets.bonesFor(instance.mesh);
        pose.assign(bind, bind + m.vertexCount);
        for (unsigned f = 0; f < h.frames; ++f) {
            const auto *palette = assets.palettes.data() + f*h.bones + bones.first;
            skinning::apply(bind, assets.skins.data() + m.firstSkin, pose.data(), m.vertexCount,
                            palette, bones.count, false);
            // Vary heading across the clip, preserving the local mesh transform.
            const float angle = f * .17f;
            const float c = std::cos(angle), s = std::sin(angle);
            dao::gfx::Matrix model;
            std::copy_n(instance.model, 16, model.begin());
            for (unsigned col = 0; col < 16; col += 4) {
                model[col] = c*instance.model[col] + s*instance.model[col+1];
                model[col+1] = c*instance.model[col+1] - s*instance.model[col];
            }
            movingColors.run(h, model.data(), pose.data(), m, instance.tint);
        }
    }
    std::printf("%s frames=%u shared_vertices=%llu\n", areaName(id), h.frames,
                static_cast<unsigned long long>(saved));
    staticColors.finish("instances");
    if (h.skins) movingColors.finish("animated");
}
#endif
} // namespace

int main(int argc, char **argv)
{
    try {
        streams();
        synthetic();
#ifdef DAO_LIGHTING_PACKS
        if (argc == 2) {
            for (auto id : {AreaId::forest, AreaId::ruins, AreaId::denerim}) area(argv[1], id);
            return 0;
        }
#else
        (void)argv;
#endif
        check(argc == 1, "Unexpected lighting test argument");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "GXM lighting check failed. %s\n", e.what());
        return 1;
    }
}
