#include "character.h"
#include "data/dds.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <glm/gtc/packing.hpp>

namespace dao::vita::convert {
namespace {
using glm::vec2;
using glm::vec3;
using glm::vec4;

struct ImageView {
    const std::uint8_t *data;
    Word w, h;

    ImageView(const gfx::Image &image, Word level = 0)
        : data(image.rgba.data()), w(image.width), h(image.height)
    {
        if (image.format != gfx::Format::rgba8 || !w || !h || !image.levels)
            throw std::runtime_error("Expected a decoded surface");
        size_t offset = 0;
        for (Word i = 1; i <= level && i < image.levels; ++i) {
            offset += size_t(w) * h * 4;
            w = std::max(1u, w / 2);
            h = std::max(1u, h / 2);
        }
        if (offset + size_t(w) * h * 4 > image.rgba.size())
            throw std::runtime_error("Truncated surface");
        data += offset;
    }

    vec4 sample(vec2 uv) const
    {
        const vec2 p = glm::fract(uv) * vec2(w,h) - .5f;
        const vec2 t = glm::fract(p);
        auto pixel = [&](int dx, int dy) {
            const Word x = (int(std::floor(p.x)) + dx + int(w)) % w;
            const Word y = (int(std::floor(p.y)) + dy + int(h)) % h;
            const auto *c = data + (size_t(y) * w + x) * 4;
            return vec4(c[0], c[1], c[2], c[3]) / 255.f;
        };
        return glm::mix(glm::mix(pixel(0,0), pixel(1,0), t.x),
                        glm::mix(pixel(0,1), pixel(1,1), t.x), t.y);
    }
};

Word powerOfTwo(Word x)
{
    Word n = 1;
    while (n <= x / 2) n *= 2;
    return n;
}

void put(Bytes &bytes, Word pixel)
{
    for (unsigned shift : {0, 8, 16, 24}) bytes.push_back(std::uint8_t(pixel >> shift));
}

gfx::Image scaled(const gfx::Image &source, Word limit)
{
    Word level = 0;
    while (level + 1 < source.levels && (std::max(source.width, source.height) >> level) > limit)
        ++level;
    const ImageView input(source, level);
    const Word w = powerOfTwo(std::min(limit, input.w));
    const Word h = powerOfTwo(std::min(limit, input.h));
    gfx::Image out{w,h,{}};
    if (w == input.w && h == input.h)
        out.rgba.assign(input.data, input.data + w*h*4);
    else {
        out.rgba.reserve(w*h*4);
        for (Word y = 0; y < h; ++y)
            for (Word x = 0; x < w; ++x)
                put(out.rgba, glm::packUnorm4x8(input.sample((vec2(x,y)+.5f)/vec2(w,h))));
    }
    return out;
}

gfx::Image nextLevel(const gfx::Image &src)
{
    const Word w = std::max(1u, src.width/2), h = std::max(1u, src.height/2);
    gfx::Image out{w,h,Bytes(w*h*4)};
    const Word row = src.height > 1 ? src.width*4 : 0, col = src.width > 1 ? 4 : 0;
    for (Word y = 0; y < h; ++y) for (Word x = 0; x < w; ++x) {
        const auto *p = src.rgba.data() + (y*src.width+x)*8;
        for (Word c = 0; c < 4; ++c)
            out.rgba[4*(y*w+x)+c] = std::uint8_t((p[c]+p[c+row]+p[c+col]+p[c+row+col]+2)/4);
    }
    return out;
}

vec3 bounce(vec4 light)
{
    return glm::mix(vec3(1), .36f + vec3(light)*2.2f + .32f*light.a, .9f);
}
} // namespace

Word color(vec3 rgb) { return glm::packUnorm4x8(vec4(glm::clamp(rgb,vec3(0),vec3(1)),1)); }

bool cutoutTexture(const gfx::Image &image)
{
    for (size_t i = 3; i < size_t(image.width)*image.height*4; i += 4)
        if (image.rgba[i] < 102) return true;
    return false;
}

gfx::Image terrain(const gfx::Geometry &geometry, const gfx::Draw &draw, Word size)
{
    // Collapse the eight-layer terrain shader to a single repeatable map.
    const auto &atlas = geometry.textures.at(draw.texture);
    const float repeats = draw.transform.normal[3];
    const float ratio = std::max(atlas.width*.5f, atlas.height*.25f) * .75f * repeats / size;
    const ImageView tiles(atlas, Word(std::round(std::log2(std::max(1.f,ratio)))));
    const ImageView left(geometry.textures.at(draw.maps[0])), right(geometry.textures.at(draw.maps[1]));
    const ImageView light(geometry.textures.at(draw.maps[2]));
    gfx::Image image{size,size,{}};
    image.rgba.reserve(size*size*4);
    for (Word y = 0; y < size; ++y) for (Word x = 0; x < size; ++x) {
        const auto uv = (vec2(x,y)+.5f)/float(size);
        const auto a = left.sample(uv), b = right.sample(uv);
        const vec2 tile = vec2(.5f,.25f) * (.125f + .75f*glm::fract(uv*repeats));
        vec3 sum(0);
        for (int i = 0; i < 4; ++i) {
            if (a[i]) sum += a[i] * vec3(tiles.sample(tile+vec2(0,.25f*i)));
            if (b[i]) sum += b[i] * vec3(tiles.sample(tile+vec2(.5f,.25f*i)));
        }
        sum /= std::max(.001f, glm::dot(a+b,vec4(1)));
        if (draw.maps[2]) sum *= bounce(light.sample(uv));
        put(image.rgba, color(sum));
    }
    return image;
}

vec3 lighting(const scene::Scene &scene, const scene::Instance &object)
{
    const auto &g = scene.geometry;
    const auto &d = object.draw;
    const auto &t = d.transform.tint;
    const vec3 tint(t[0],t[1],t[2]);
    // GXM supplies directional light per vertex. Keep only baked bounce
    // here. Terrain already contains its light map in the combined surface.
    if (!d.maps[2] || d.transform.normal[3] > 0) return tint;
    const ImageView light(g.textures.at(d.maps[2]));
    vec3 sum(0);
    unsigned samples = 0;
    for (Word i = 0; i < d.count; i += std::max(1u, d.count/256)) {
        const auto &p = g.vertices.at(g.indices.at(d.first+i));
        sum += bounce(light.sample({p.lightU,p.lightV}));
        ++samples;
    }
    return tint * (sum/float(samples));
}

// Bake diffuse tint, tattoo and brow layers into one surface for the GXM
// renderer. Specular, wrinkle and normal maps need the full PC shaders.
gfx::Image characterTexture(const data::Installation &game, const Textures &maps, const Part &part,
                            const MorphNode &node, Word maxSize)
{
    const bool plain = !part.head && part.tint.opacity==vec4(0);
    const auto read = [&](const char *key) {
        auto name = maps.at(key);
        if (name.find('.') == std::string::npos) name += ".dds";
        const auto bytes = game.read(name);
        if (plain)
            return data::textureDds({bytes.data(),bytes.size()},false,false,maxSize);
        return data::decodeDds({bytes.data(),bytes.size()},true,maxSize);
    };
    if (plain) return read("mml_tdiffuse");
    const auto parameter = [&](const char *key, size_t index) {
        const auto it = node.parameters.find(key);
        return it!=node.parameters.end() && it->second.size()>index ? it->second[index] : vec4(0);
    };
    Tint tint = part.tint;
    // MORP values alternate between diffuse and specular, beginning with
    // opacity. Facial materials can override the entire four-channel tint.
    const auto colors = node.parameters.find("mml_vtintmaskcolours");
    if (colors != node.parameters.end() && !colors->second.empty()) {
        tint.opacity = colors->second[0];
        for (int i = 0; i < 4 && size_t(2+2*i)<colors->second.size(); ++i)
            tint.rgb[i] = vec3(colors->second[2+2*i]);
    }
    const bool hair = maps.count("mml_tpackedtexture");
    auto image = read(hair ? "mml_tpackedtexture" : "mml_tdiffuse");
    const auto layer = [&](const char *key, bool enabled) {
        if (enabled && maps.count(key)) return read(key);
        return gfx::Image{1,1,{0,0,0,0}};
    };
    const vec4 tattoo = parameter("mml_vtattooparameters",0);
    const vec4 brows = parameter("g_vfacialhairweights",0);
    const vec3 browColor(parameter("g_vfacialhaircolour",0));
    const auto channels = layer("mml_ttintmask",!hair && tint.opacity!=vec4(0));
    const auto tattoos = layer("mml_ttattoomask",tattoo!=vec4(0));
    const auto stubble = layer("mml_tbrowstubble",brows!=vec4(0));
    const ImageView mask(channels), ink(tattoos), brow(stubble);
    for (Word y = 0; y < image.height; ++y) for (Word x = 0; x < image.width; ++x) {
        const auto uv = (vec2(x,y)+.5f)/vec2(image.width,image.height);
        auto *pixel = image.rgba.data()+4*(size_t(y)*image.width+x);
        vec3 rgb = vec3(pixel[0],pixel[1],pixel[2])/255.f;
        if (hair) {
            // The packed hair atlas stores coverage in blue.
            pixel[3] = pixel[2];
            rgb = glm::mix(tint.rgb[1],tint.rgb[0],rgb.x*glm::clamp(tint.opacity.r,0.f,1.f));
        } else {
            if (!part.lashes) pixel[3] = 255;
            if (tint.opacity!=vec4(0)) {
                const auto weight = glm::clamp(mask.sample(uv)*tint.opacity,vec4(0),vec4(1));
                for (int i = 0; i < 4; ++i) rgb *= glm::mix(vec3(1),tint.rgb[i],weight[i]);
            }
            if (tattoo!=vec4(0)) {
                const auto weight = glm::clamp(ink.sample(uv)*tattoo,vec4(0),vec4(1));
                for (int i = 0; i < 4; ++i) if (weight[i])
                    rgb = glm::mix(rgb,vec3(parameter("mml_vtattooparameters",1+i)),weight[i]);
            }
            if (brows!=vec4(0))
                rgb = glm::mix(rgb,browColor,glm::clamp(glm::dot(brow.sample(uv),brows),0.f,1.f));
        }
        const Word c = color(rgb);
        for (Word i = 0; i < 3; ++i) pixel[i] = std::uint8_t(c>>(i*8));
    }
    return image;
}

Word Pack::texture(const gfx::Image &source, Word maxSize, bool alpha)
{
    auto image = scaled(source,maxSize);
    const auto format = compressed ? (alpha ? bc3 : bc1) : rgba8;
    Texture record{image.width,image.height,format,0,Word(pixels.size()),0};
    do {
        if (compressed) encodeBlocks(image,alpha,pixels);
        else pixels.insert(pixels.end(),image.rgba.begin(),image.rgba.end());
        if (pixels.size() > 56*1024*1024)
            throw std::runtime_error("Texture payload exceeds 56 MiB, use --bc or reduce --max-texture");
        ++record.levels;
        if (image.width == 1 && image.height == 1) break;
        image = nextLevel(image);
    } while (true);
    record.bytes = Word(pixels.size()) - record.offset;
    textures.push_back(record);
    return Word(textures.size()-1);
}
} // namespace dao::vita::convert
