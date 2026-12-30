// PC-side content preview. Vulkan uses its own shaders and sampler.
// These images do not establish GXM correctness or device performance.
#include "bench.h"
#include "gxm/contacts.h"
#include "trial.h"
#include <glm/packing.hpp>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <algorithm>
#include <cmath>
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

// Reproduce the reduced world + native HUD layout. The desktop sampler
// and lighting still differ from GXM. Use this only for content reviews.
void compositeWorld(gfx::Image &image)
{
    if (image.width == 960 && image.height == 544) return;
    if ((image.width != 720 || image.height != 408) &&
        (image.width != 480 || image.height != 272))
        throw std::runtime_error("Unexpected preview size");
    gfx::Image output{960,544,{}};
    output.rgba.resize(960*544*4);
    for (unsigned y = 0; y < output.height; ++y) {
        const float v = std::clamp((y+.5f)*image.height/output.height-.5f,0.f,float(image.height-1));
        const unsigned a = unsigned(v), b = std::min(a+1,image.height-1);
        for (unsigned x = 0; x < output.width; ++x) {
            const float u = std::clamp((x+.5f)*image.width/output.width-.5f,0.f,float(image.width-1));
            const unsigned l = unsigned(u), r = std::min(l+1,image.width-1);
            for (unsigned k = 0; k < 4; ++k) {
                const auto row = [&](unsigned j) {
                    const auto *src = image.rgba.data()+j*image.width*4+k;
                    return src[l*4]+(src[r*4]-src[l*4])*(u-l);
                };
                const auto top = row(a);
                output.rgba[(y*output.width+x)*4+k] = std::uint8_t(std::lround(top+(row(b)-top)*(v-a)));
            }
        }
    }
    image = std::move(output);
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
        data.textures.push_back({1,1,{255,255,255,255}});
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
        data.vertices.resize(header.vertices);
        data.indices.resize(header.indices);
        for (const auto &b : f.batches) {
            const auto &m = meshes.at(b.mesh);
            unsigned first = m.firstIndex;
            if (b.animated && !b.poseRevision) {
                // An action can have its own pose while other placements
                // still use this mesh's shared idle stream.
                const auto base = unsigned(data.vertices.size());
                first = unsigned(data.indices.size());
                for (unsigned i=0; i<m.vertexCount; ++i) data.vertices.push_back(unpack(b.animated[i]));
                for (unsigned i=0; i<m.indexCount; ++i)
                    data.indices.push_back(base+(data.indices[m.firstIndex+i]-m.firstVertex));
            } else if (b.animated) {
                std::transform(b.animated, b.animated + m.vertexCount,
                               data.vertices.begin() + m.firstVertex, unpack);
            }
            gfx::Draw d{first,m.indexCount,m.texture};
            d.alphaBlend = !(m.flags & cutout) && ((m.flags & billboard) || (b.tint >> 24) != 255);
            auto &t = d.transform;
            t.clip = b.clip;
            for (unsigned i = 0; i < 3; ++i) {
                std::copy_n(b.model.data()+4*i,3,t.normal.data()+4*i);
                t.tint[i] = channel(b.tint,i);
            }
            t.tint[3] = (m.flags & unlit) ? 0.f : 1.f;
            g.draws.push_back(d);
        }
        std::array<gxm::Flat,gxm::maxContactVertices> contacts;
        const unsigned count = gxm::buildContacts(f.contacts,contacts.data());
        if (count) {
            const auto base = unsigned(data.vertices.size());
            for (unsigned i = 0; i < count*gxm::verticesPerContact; ++i) {
                const auto &v = contacts[i];
                data.vertices.push_back({v.x,v.y,v.z,0,0,0,0,1,v.color});
            }
            gfx::Draw shadows{unsigned(data.indices.size()),count*gxm::indicesPerContact,header.textures};
            for (unsigned i = 0; i < shadows.count; ++i)
                data.indices.push_back(base + gxm::contactIndices[i]);
            shadows.transform.clip = f.contacts.clip;
            shadows.alphaBlend = true;
            g.draws.insert(std::find_if(g.draws.begin(), g.draws.end(),
                [](const gfx::Draw &d){ return d.alphaBlend; }),shadows);
        }
        // Re-upload after CPU animation only for individual preview stills.
        renderer.upload(data);
        if (!renderer.render(g,out)) throw std::runtime_error("Vulkan preview failed");
        if (out) {
            compositeWorld(*out);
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
    const bool replay = argc == 6 && std::string(argv[4]) == "--photo";
    if (argc < 3 || (argc > 5 && !replay) || (argc == 5 && std::string(argv[4]) != "walk")) {
        std::fprintf(stderr,"usage: dao_area_preview PACKS OUTPUT_DIR [forest|ruins|denerim|all] "
                            "[walk | --photo 'NUMERIC PLAN']\n");
        return 2;
    }
    const auto trial = replay ? Trial::parse(argv[5]) : std::optional<Trial>{};
    if (replay && !trial) throw std::invalid_argument("Invalid recording");
    const unsigned width = trial ? trial->width() : 960, height = trial ? trial->height() : 544;
    Preview preview;
    if (trial) preview.resize(width,height);
    std::printf("Desktop preview / %s\n",preview.renderer.deviceName().c_str());
    bool rendered = false;
    for (auto id : {AreaId::forest, AreaId::ruins, AreaId::denerim}) {
        if (argc > 3 && std::string(argv[3]) != "all" && std::string(argv[3]) != areaName(id)) continue;
        Scene scene(AssetPack::load(argv[1],id),preview,trial ? trial->actorLimit() : Population::capacity);
        Frame frame;
        auto shot = [&](const char *name, Overlay::Mode mode = Overlay::Mode::minimal) {
            scene.prepare(frame,width,height);
            drawHud(frame,scene,{mode,width,height});
            dao::gfx::Image image{};
            preview.render(frame,&image);
            const std::string path = std::string(argv[2]) + "/" + areaName(id) + name + ".png";
            if (!stbi_write_png(path.c_str(),960,544,4,image.rgba.data(),960*4))
                throw std::runtime_error("Cannot save preview to destination directory");
            const auto &s = scene.stats();
            std::printf("%s%s  %u draws  %u triangles  %u player parts  %.3f m  %u blocked"
                        "  %u party parts  %.3f m  %u blocked  %u residents  %u resident parts\n",
                        areaName(id),name,s.visible,s.triangles,s.playerDraws,s.travelled,s.blocked,
                        s.companionDraws,s.companionTravelled,s.companionBlocked,s.residents,s.residentDraws);
            rendered = true;
        };
        if (trial) {
            const std::string directory = argv[1];
            replayPhoto({directory,"preview",id,{},{},&*trial},scene,frame);
            std::printf("PC photo %ux%u, full texture chains, %u ticks, input CRC %u\n",
                        width,height,trial->ticks(),trial->crc());
            shot(("-photo-"+std::to_string(trial->crc())).c_str());
            continue;
        }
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
