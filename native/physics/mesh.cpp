#include "mesh.h"
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace dao::collision {
namespace {
using Byte = unsigned char;
using Word = std::uint32_t;

void require(bool condition, const char *reason)
{
    if (!condition) throw std::invalid_argument(reason);
}

Word load(const Byte *p, unsigned width = 4)
{
    Word value = p[0];
    for (unsigned i = 1; i < width; ++i) value |= Word(p[i]) << (8 * i);
    return value;
}

void append(std::vector<Byte> &out, Word value)
{
    for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<Byte>(value >> (8 * i)));
}

float component(const Byte *p)
{
    const auto bits = load(p);
    float f;
    static_assert(sizeof(f) == sizeof(bits));
    std::memcpy(&f, &bits, sizeof(f));
    require(std::isfinite(f), "Nonfinite mesh vertex");
    return f;
}

bool validWidth(unsigned width) { return width == 1 || width == 2 || width == 4; }
} // namespace

Mesh decodeMesh(const void *data, size_t length, bool convex)
{
    require(data && length >= 16, "Short collision mesh header");
    const auto *p = static_cast<const Byte *>(data);
    size_t offset;
    Word count, faces, width = 4;
    Mesh out;
    const bool portable = std::memcmp(p, "DMC1", 4) == 0;
    if (portable) {
        const Word flags = load(p + 4);
        require((flags & ~3u) == 0 && bool(flags & 1) == convex, "Unexpected mesh flags");
        out.flipNormals = (flags & 2) != 0;
        count = load(p + 8);
        faces = load(p + 12);
        offset = 16;
    } else if (!convex) {
        require(length >= 36 && std::memcmp(p, "NXS\1MESH", 8) == 0 && load(p + 8) == 1,
                "Unsupported PC triangle stream");
        const auto flags = load(p + 12);
        require((flags & 24) != 24, "Ambiguous mesh index width");
        width = (flags & 8) ? 1 : (flags & 16) ? 2 : 4;
        count = load(p + 28);
        faces = load(p + 32);
        offset = 36;
    } else {
        require(length >= 64 && std::memcmp(p, "NXS\1CVXM", 8) == 0 && load(p + 8) == 3 &&
                std::memcmp(p + 16, "ICE\1CLHL", 8) == 0 && std::memcmp(p + 28, "ICE\1CVHL", 8) == 0 &&
                load(p + 36) == 5, "Unsupported PC convex stream");
        count = load(p + 40);
        faces = load(p + 44);
        offset = 64;
    }
    require(count >= (convex ? 4u : 3u) && count <= INT32_MAX && faces > 0 &&
            count <= (length - offset) / 12, "Invalid mesh vertex range");
    const Byte *points = p + offset;
    offset += size_t(count) * 12;
    if (convex && !portable) {
        require(length - offset >= 4, "Missing hull index encoding");
        const auto maxIndex = load(p + offset);
        require(maxIndex < count, "Invalid hull index limit");
        width = maxIndex <= 255 ? 1 : maxIndex <= 65535 ? 2 : 4;
        offset += 4;
    }
    require(faces <= (length - offset) / (3 * width), "Short triangle array");
    out.points.reserve(count);
    for (Word i = 0; i < count; ++i, points += 12)
        out.points.push_back({component(points), component(points + 4), component(points + 8)});
    const size_t indices = size_t(faces) * 3;
    out.indices.reserve(indices);
    for (size_t i = 0; i < indices; ++i, offset += width) {
        const auto index = load(p + offset, width);
        require(index < count, "Missing triangle vertex");
        out.indices.push_back(static_cast<std::int32_t>(index));
    }
    return out;
}

std::vector<Byte> packMesh(bool convex, const void *vertices, unsigned count, unsigned stride,
                           const void *indices, unsigned triangles, unsigned width, bool flip)
{
    require(vertices && indices && count >= (convex ? 4u : 3u) && stride >= 12 && triangles && validWidth(width),
            "Invalid runtime collision geometry");
    const std::uint64_t length = 16 + 12ull * (std::uint64_t(count) + triangles);
    require(length <= UINT32_MAX && std::uint64_t(count) * stride <= SIZE_MAX, "Mesh too large");
    std::vector<Byte> out{'D', 'M', 'C', '1'};
    out.reserve(static_cast<size_t>(length));
    append(out, (convex ? 1u : 0u) | (flip ? 2u : 0u));
    append(out, count);
    append(out, triangles);
    for (size_t i = 0; i < count; ++i) {
        auto *point = static_cast<const Byte *>(vertices) + i * stride;
        for (unsigned j = 0; j < 12; j += 4) {
            Word bits;
            std::memcpy(&bits, point + j, 4);
            append(out, bits);
        }
    }
    for (size_t i = 0; i < 3 * size_t(triangles); ++i) {
        auto *at = static_cast<const Byte *>(indices) + i * width;
        Word index = 0;
        if (width == 4) std::memcpy(&index, at, 4);
        else if (width == 2) {
            std::uint16_t value;
            std::memcpy(&value, at, 2);
            index = value;
        } else index = *at;
        require(index < count, "Missing runtime mesh vertex");
        append(out, index);
    }
    return out;
}
} // namespace dao::collision
