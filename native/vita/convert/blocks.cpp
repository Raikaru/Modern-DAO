#include "pack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/gtc/packing.hpp>

namespace dao::vita::convert {
namespace {
using glm::vec3;
using Byte = std::uint8_t;

struct Tile {
    vec3 rgb[16];
    Byte alpha[16];
};

void alphaBlock(const Tile &tile, Bytes &out)
{
    const auto [lo,hi] = std::minmax_element(std::begin(tile.alpha),std::end(tile.alpha));
    std::uint64_t packed = *hi | (Word(*lo)<<8);
    if (*hi != *lo) {
        int palette[8] = {*hi,*lo};
        for (int i = 1; i <= 6; ++i) palette[i+1] = ((7-i) * (*hi) + i * (*lo))/7;
        for (int i = 0; i < 16; ++i) {
            int best = 0;
            for (int j = 1; j < 8; ++j)
                if (std::abs(tile.alpha[i]-palette[j]) < std::abs(tile.alpha[i]-palette[best])) best = j;
            packed |= std::uint64_t(best)<<(16+3*i);
        }
    }
    for (int i = 0; i < 8; ++i) out.push_back(Byte(packed>>(8*i)));
}

Word rgb565(vec3 value)
{
    const auto c = glm::uvec3(glm::clamp(value,vec3(0),vec3(255))*(vec3(31,63,31)/255.f)+.5f);
    return (c.r<<11) | (c.g<<5) | c.b;
}

vec3 expanded(Word color)
{
    const Word r = color>>11, g = (color>>5)&63, b = color&31;
    return {float((r<<3)|(r>>2)),float((g<<2)|(g>>4)),float((b<<3)|(b>>2))};
}

// Four-color BC1 block. The same representation follows BC3's alpha block.
// Fit endpoints along the dominant color direction, then refine them with
// one least squares solve for the selected interpolants.
void colorBlock(const Tile &tile, Bytes &out)
{
    vec3 average(0);
    for (vec3 c : tile.rgb) average += c/16.f;
    glm::mat3 covariance(0);
    vec3 axis(0);
    for (vec3 c : tile.rgb) {
        const vec3 d = c-average;
        covariance += glm::outerProduct(d,d);
        if (glm::dot(d,d) > glm::dot(axis,axis)) axis = d;
    }
    for (int i = 0; i < 4; ++i) {
        const vec3 v = covariance*axis;
        if (glm::dot(v,v) < 1.e-10f) break;
        axis = glm::normalize(v);
    }
    float lo = 0, hi = 0;
    for (vec3 color : tile.rgb) {
        const float distance = glm::dot(color-average,axis);
        lo = std::min(lo,distance);
        hi = std::max(hi,distance);
    }
    vec3 a = average+axis*hi, b = average+axis*lo;
    std::uint64_t packed = 0;
    float best = 1.e10f;
    for (int pass = 0; pass < 2; ++pass) {
        Word x = rgb565(a), y = rgb565(b);
        if (x < y) std::swap(x,y);
        if (x == y) {
            if (x < 65535) ++x;
            else --y;
        }
        const vec3 c0 = expanded(x), c1 = expanded(y);
        const vec3 palette[4] = {c0,c1,glm::floor((2.f*c0+c1)/3.f),glm::floor((c0+2.f*c1)/3.f)};
        Word selectors = 0;
        float error = 0, xx = 0, xy = 0, yy = 0;
        vec3 cx(0),cy(0);
        for (int i = 0; i < 16; ++i) {
            const vec3 c = tile.rgb[i];
            Word index = 0;
            float distance = 1.e8f;
            for (Word j = 0; j < 4; ++j) {
                const vec3 d = c - palette[j];
                const float e = glm::dot(d,d);
                if (e < distance) { index = j; distance = e; }
            }
            selectors |= index<<(2*i);
            error += distance;
            constexpr float weights[] = {1,0,2.f/3,1.f/3};
            const float u = weights[index], v = 1-u;
            xx += u*u; xy += u*v; yy += v*v;
            cx += u*c; cy += v*c;
        }
        if (error < best) {
            packed = x | (y<<16) | (std::uint64_t(selectors)<<32);
            best = error;
        }
        const float det = xx*yy-xy*xy;
        if (det < 1.e-5f || !best) break;
        a = (cx*yy-cy*xy)/det;
        b = (cy*xx-cx*xy)/det;
    }
    for (int i = 0; i < 8; ++i) out.push_back(Byte(packed>>(8*i)));
}
} // namespace

void encodeBlocks(const gfx::Image &image, bool alpha, Bytes &out)
{
    // A mip smaller than 4x4 still occupies one complete block.
    for (Word y = 0; y < image.height; y+=4) for (Word x = 0; x < image.width; x+=4) {
        Tile tile{};
        for (Word i = 0; i < 16; ++i) {
            const Word row = std::min(y+i/4,image.height-1), col = std::min(x+i%4,image.width-1);
            const auto *c = image.rgba.data()+4*(row*image.width+col);
            tile.rgb[i] = vec3(c[0],c[1],c[2]);
            tile.alpha[i] = c[3];
        }
        if (alpha) alphaBlock(tile,out);
        colorBlock(tile,out);
    }
}
} // namespace dao::vita::convert
