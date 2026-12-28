#include "dds.h"

#include <algorithm>

namespace dao::data {
namespace {
using Pixel = std::array<uint8_t, 4>;
constexpr Word dxt1 = 0x31545844, dxt3 = 0x33545844, dxt5 = 0x35545844;

Pixel rgb565(uint16_t v)
{
    const unsigned r = v >> 11, g = (v >> 5) & 63, b = v & 31;
    return {uint8_t((r << 3) | (r >> 2)), uint8_t((g << 2) | (g >> 4)),
            uint8_t((b << 3) | (b >> 2)), 255};
}

void block(View data, Word format, Pixel *pixels)
{
    const bool bc1 = format == dxt1;
    const auto color = data.sub(bc1 ? 0 : 8, 8);
    const auto a = color.get<uint16_t>(0), b = color.get<uint16_t>(2);
    Pixel pal[4]{rgb565(a), rgb565(b), {}, {}};
    for (int k = 0; k < 4; ++k) {
        const int x = pal[0][k], y = pal[1][k];
        if (bc1 && a <= b) pal[2][k] = uint8_t((x+y)/2);
        else {
            pal[2][k] = uint8_t((2*x+y)/3);
            pal[3][k] = uint8_t((x+2*y)/3);
        }
    }
    const Word colors = color.word(4);
    for (int i = 0; i < 16; ++i) pixels[i] = pal[(colors >> (2*i)) & 3];
    if (bc1) return;
    const auto alpha = data.get<uint64_t>(0);
    if (format == dxt3) {
        for (int i = 0; i < 16; ++i) pixels[i][3] = uint8_t(((alpha >> (4*i)) & 15) * 17);
        return;
    }
    const auto x = data.p[0], y = data.p[1];
    uint8_t palette[8] = {x,y,0,0,0,0,0,255};
    const int divisor = x > y ? 7 : 5;
    for (int i = 1; i < divisor; ++i)
        palette[i+1] = uint8_t(((divisor-i)*x + i*y)/divisor);
    for (int i = 0; i < 16; ++i) pixels[i][3] = palette[(alpha >> (16+3*i)) & 7];
}

struct Channel {
    Word shift = 0, mask = 0;
    explicit Channel(Word value) : mask(value)
    {
        while (mask && !(mask & 1)) { ++shift; mask >>= 1; }
        if (mask > 0xffff || (mask & (mask + 1))) throw std::runtime_error("Unsupported DDS bit mask");
    }
    uint8_t read(Word pixel) const
    {
        return mask ? uint8_t((((pixel >> shift) & mask)*255 + mask/2)/mask) : 255;
    }
};
} // namespace

gfx::Image decodeDds(View data, bool keepAlpha, Word maxDimension)
{
    if (data.ascii(0, 4) != "DDS " || data.word(4) != 124 || data.word(76) != 32)
        throw std::runtime_error("Invalid DDS header");
    Word w = data.word(16), h = data.word(12);
    if (!w || !h || w > 16384 || h > 16384 || !maxDimension) throw std::runtime_error("Invalid DDS size");
    const Word fmt = data.word(84), bits = data.word(88);
    const bool compressed = (data.word(80) & 4) != 0;
    if (compressed ? fmt != dxt1 && fmt != dxt3 && fmt != dxt5 :
        !(data.word(80) & 64) || (bits != 16 && bits != 24 && bits != 32))
        throw std::runtime_error("Unsupported DDS format");
    const Word step = compressed ? (fmt == dxt1 ? 8 : 16) : bits / 8;
    const auto size = [&]() -> size_t {
        return compressed ? size_t((w+3)/4) * ((h+3)/4) * step : size_t(w)*h*step;
    };
    size_t offset = 128;
    Word mips = data.word(28);
    while (mips > 1 && std::max(w, h) > maxDimension) {
        offset += size();
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
        --mips;
    }
    if (w > 4096 || h > 4096) throw std::runtime_error("DDS level exceeds upload limit");
    const auto level = data.sub(offset, size());
    gfx::Image out{w, h, Bytes(size_t(w)*h*4)};
    if (compressed) {
        size_t pos = 0;
        for (Word y = 0; y < h; y += 4) for (Word x = 0; x < w; x += 4) {
            Pixel tile[16];
            block(level.sub(pos, step), fmt, tile);
            pos += step;
            for (Word j = 0; j < 4 && y+j < h; ++j)
                std::memcpy(&out.rgba[((y+j)*w+x)*4], tile+4*j, std::min(4u, w-x)*4);
        }
    } else {
        const Channel mask[]{Channel(data.word(92)), Channel(data.word(96)),
                             Channel(data.word(100)), Channel(data.word(104))};
        for (size_t i = 0; i < size_t(w)*h; ++i) {
            Word v = 0;
            std::memcpy(&v, level.p + i*step, step);
            for (int k = 0; k < 4; ++k) out.rgba[4*i+k] = mask[k].read(v);
        }
    }
    if (!keepAlpha)
        for (size_t i = 3; i < out.rgba.size(); i += 4) out.rgba[i] = 255;
    return out;
}

gfx::Image textureDds(View data, bool keepAlpha, bool allowBC, Word maxDimension)
{
    if (data.ascii(0, 4) != "DDS " || data.word(4) != 124 || data.word(76) != 32)
        throw std::runtime_error("Invalid DDS header");
    Word w = data.word(16), h = data.word(12);
    if (!w || !h || w > 16384 || h > 16384 || !maxDimension)
        throw std::runtime_error("Invalid DDS dimensions");
    const Word fmt = data.word(84), levels = std::max(1u, data.word(28));
    if (levels > 15 || !(std::max(w,h) >> (levels-1)))
        throw std::runtime_error("Invalid DDS mip count");
    if (allowBC && (data.word(80) & 4) && (fmt == dxt1 || fmt == dxt3 || fmt == dxt5)) {
        const auto format = fmt == dxt1 ? gfx::Format::bc1 : fmt == dxt3 ? gfx::Format::bc2 : gfx::Format::bc3;
        size_t first = 128, end = 128;
        unsigned skip = 0;
        for (Word i = 0; i < levels; ++i) {
            const auto width = std::max(1u, w >> i), height = std::max(1u, h >> i);
            end += size_t((width+3)/4) * ((height+3)/4) * (fmt == dxt1 ? 8 : 16);
            if (i+1 < levels && std::max(width, height) > maxDimension) {
                first = end;
                ++skip;
            }
        }
        const auto chain = data.sub(first, end-first);
        return {std::max(1u, w >> skip), std::max(1u, h >> skip),
                Bytes(chain.p, chain.p + chain.size), format, levels-skip, !keepAlpha};
    }
    auto image = decodeDds(data, keepAlpha, maxDimension);
    w = image.width;
    h = image.height;
    size_t start = 0;
    auto &bytes = image.rgba;
    while (w > 1 || h > 1) {
        const Word nw = std::max(1u,w/2), nh = std::max(1u,h/2);
        const size_t dst = bytes.size();
        bytes.resize(dst + size_t(nw)*nh*4);
        for (Word y = 0; y < nh; ++y) for (Word x = 0; x < nw; ++x) {
            const auto a = start + (2*y*w + 2*x)*4;
            const auto b = a + (w > 1 ? 4 : 0);
            const auto row = h > 1 ? w*4 : 0;
            for (unsigned c = 0; c < 4; ++c)
                bytes[dst+(y*nw+x)*4+c] = uint8_t((bytes[a+c] + bytes[b+c] + bytes[a+row+c] +
                                                   bytes[b+row+c] + 2) / 4);
        }
        ++image.levels;
        w = nw;
        h = nh;
        start = dst;
    }
    return image;
}
} // namespace dao::data
