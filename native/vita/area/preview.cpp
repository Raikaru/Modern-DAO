// PC-side content preview. Vulkan uses its own shaders and sampler.
// These images do not establish GXM correctness or device performance.
#include "hud.h"
#include <glm/packing.hpp>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace dao::vita {
namespace {
float channel(std::uint32_t x, unsigned i) { return float((x >> (8*i)) & 255) / 255; }

gfx::Vertex unpack(const Vertex &v)
{
    const auto uv = glm::unpackHalf2x16(v.u | (std::uint32_t(v.v) << 16));
    return {v.x,v.y,v.z,uv.x,uv.y,v.nx/127.f,v.ny/127.f,v.nz/127.f,v.rgba};
}

class Preview final : public Renderer {
public:
    void upload(const Upload &u) override
    {
        header = u.header;
        meshes.assign(u.meshes, u.meshes + header.meshes);
        data = {};
        data.vertices.resize(header.vertices);
        std::transform(u.vertices, u.vertices+header.vertices, data.vertices.begin(), unpack);
        data.indices.resize(header.indices);
        for (const auto &m : meshes)
            for (unsigned i = m.firstIndex; i < m.firstIndex + m.indexCount; ++i)
                data.indices[i] = m.firstVertex + u.indices[i];
        for (unsigned i = 0; i < header.textures; ++i) {
            const auto &t = u.textures[i];
            const auto *begin = u.texels + t.offset;
            const auto format = t.format == bc1 ? gfx::Format::bc1 :
                                t.format == bc3 ? gfx::Format::bc3 : gfx::Format::rgba8;
            data.textures.push_back({t.width,t.height,{begin,begin+t.bytes},format,t.levels});
        }
    }
    void resize(unsigned w, unsigned h) override { renderer.resize(w,h); }
    gfx::Usage usage() const override { return renderer.usage(); }

    gfx::Timing render(const Frame &f, gfx::Image *out) override
    {
        gfx::Frame g;
        for (unsigned i = 0; i < 3; ++i) {
            g.clear[i] = channel(f.clear,i);
            g.lighting.ambient[i] = header.ambient[i];
            g.lighting.direct[i] = header.direct[i];
            g.lighting.sun[i] = header.sun[i];
        }
        for (const auto &b : f.batches) {
            const auto &m = meshes.at(b.mesh);
            if (b.animated)
                std::transform(b.animated, b.animated + m.vertexCount,
                               data.vertices.begin() + m.firstVertex, unpack);
            gfx::Draw d{m.firstIndex,m.indexCount,m.texture};
            auto &t = d.transform;
            t.clip = b.clip;
            for (unsigned i = 0; i < 3; ++i) {
                std::copy_n(b.model.data()+4*i,3,t.normal.data()+4*i);
                t.tint[i] = channel(b.tint,i);
            }
            t.tint[3] = (m.flags & unlit) ? 0.f : 1.f;
            g.draws.push_back(d);
        }
        // Re-upload after CPU animation only for individual preview stills.
        renderer.upload(data);
        if (!renderer.render(g,out)) throw std::runtime_error("Vulkan preview failed");
        if (out) {
            if (out->width != 960 || out->height != 544) throw std::runtime_error("Unexpected preview size");
            for (const auto r : f.ui)
                for (unsigned y = r.y; y < r.y + r.h; ++y)
                    for (unsigned x = r.x; x < r.x + r.w; ++x) {
                        auto *pixel = out->rgba.data() + (y * out->width + x)*4;
                        const auto a = r.rgba >> 24;
                        for (unsigned k = 0; k < 3; ++k) {
                            const auto value = (r.rgba >> (8*k)) & 255;
                            pixel[k] = std::uint8_t((value*a + pixel[k]*(255-a)+127)/255);
                        }
                    }
        }
        return {};
    }
    gfx::Renderer renderer{960,544};
private:
    Header header{};
    gfx::Geometry data;
    std::vector<Mesh> meshes;
};
} // namespace
} // namespace dao::vita

int main(int argc, char **argv) try
{
    using namespace dao::vita;
    if (argc < 3 || argc > 5) {
        std::fprintf(stderr,"usage: dao_area_preview PACKS OUTPUT_DIR [forest|ruins|denerim|all] [walk]\n");
        return 2;
    }
    Preview preview;
    std::printf("Desktop preview / %s\n",preview.renderer.deviceName().c_str());
    bool rendered = false;
    for (auto id : {AreaId::forest, AreaId::ruins, AreaId::denerim}) {
        if (argc > 3 && std::string(argv[3]) != "all" && std::string(argv[3]) != areaName(id)) continue;
        Scene scene(AssetPack::load(argv[1],id),preview);
        Frame frame;
        auto shot = [&](const char *name, Overlay::Mode mode = Overlay::Mode::minimal) {
            scene.prepare(frame,960,544);
            drawHud(frame,scene,{mode,960,544});
            dao::gfx::Image image{};
            preview.render(frame,&image);
            const std::string path = std::string(argv[2]) + "/" + areaName(id) + name + ".png";
            if (!stbi_write_png(path.c_str(),960,544,4,image.rgba.data(),960*4))
                throw std::runtime_error("Cannot save preview to destination directory");
            const auto &s = scene.stats();
            std::printf("%s%s  %u draws  %u triangles  %u player parts  %.3f m  %u blocked"
                        "  %u party parts  %.3f m  %u blocked\n",
                        areaName(id),name,s.visible,s.triangles,s.playerDraws,s.travelled,s.blocked,
                        s.companionDraws,s.companionTravelled,s.companionBlocked);
            rendered = true;
        };
        shot("");
        if (argc == 5 && std::string(argv[4]) == "walk") {
            for (int i = 0; i < 25; ++i) scene.tick({0,.6f});
            shot("-walk");
            for (int i = 0; i < 38; ++i) scene.tick({0,0,1});
            shot("-face",Overlay::Mode::controls);
        }
    }
    return rendered ? 0 : 2;
} catch (const std::exception &e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
