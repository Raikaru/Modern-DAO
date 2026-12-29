#include "physics/mesh.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace dao::collision;
namespace {
void check(bool ok, const char *why)
{
    if (!ok) throw std::runtime_error(why);
}

// Same per-word fingerprint as probes/phys_common.h, without linking an SDK.
struct Fingerprint {
    std::uint64_t value = 14695981039346656037ull;
    void add(std::uint32_t word)
    {
        for (unsigned i = 0; i < 4; ++i, word >>= 8) value = (value ^ (word & 255u)) * 1099511628211ull;
    }
    void addFloat(float x)
    {
        std::uint32_t bits;
        std::memcpy(&bits, &x, 4);
        add(bits);
    }
};

void testPack()
{
    const float points[][4] = {{0,0,0,8},{2,0,0,9},{0,1,0,8},{0,0,1,9}};
    const std::uint16_t indices[] = {0,1,2, 0,3,1, 1,3,2, 2,3,0};
    for (bool convex : {false,true}) {
        auto bytes = packMesh(convex, points, 4, 16, indices, 4, 2, true);
        auto mesh = decodeMesh(bytes.data(), bytes.size(), convex);
        check(mesh.points.size() == 4 && mesh.points[1].x == 2 && mesh.flipNormals, "vertex stride");
        check(mesh.indices.size() == 12 && mesh.indices[4] == 3, "index stride");
        for (size_t n = 0; n < bytes.size(); ++n) {
            try { decodeMesh(bytes.data(), n, convex); }
            catch (const std::invalid_argument &) { continue; }
            throw std::runtime_error("truncated mesh was accepted");
        }
        bytes.back() = 1;
        try { decodeMesh(bytes.data(), bytes.size(), convex); }
        catch (const std::invalid_argument &) { continue; }
        throw std::runtime_error("invalid index accepted");
    }
}

void testAssets(const char *name, const char *control)
{
    std::ifstream stream(name, std::ios::binary);
    std::ifstream reference;
    std::string line;
    if (control) {
        reference.open(control);
        check(bool(std::getline(reference, line)) && line.find("vertex_fingerprint") != std::string::npos, "control CSV");
    }
    check(bool(stream), "geometry stream");
    unsigned total = 0, matched = 0;
    size_t vertices = 0, triangles = 0;
    while (stream.peek() != EOF) {
        char tag[5]{};
        std::uint32_t size;
        check(bool(stream.read(tag, 4).read(reinterpret_cast<char *>(&size), 4)) && size >= 12 && size < (256u << 20),
              "invalid mesh header");
        std::vector<char> data(size);
        check(bool(stream.read(data.data(), size)) && !std::memcmp(data.data() + 4, tag, 4), "invalid mesh record");
        if (control) check(bool(std::getline(reference, line)), "missing control record");
        unsigned id = total++;
        if (!std::strcmp(tag, "CLTH")) continue;
        auto m = decodeMesh(data.data(), data.size(), !std::strcmp(tag, "CVXM"));
        Fingerprint points, indices;
        for (const auto &p : m.points) {
            points.addFloat(p.x);
            points.addFloat(p.y);
            points.addFloat(p.z);
        }
        for (auto index : m.indices) indices.add(index);
        if (control) {
            unsigned sourceId, length, read, v, t;
            unsigned long long vp, ip;
            char type[5]{};
            check(std::sscanf(line.c_str(), "%u,%4[^,],%u,%u,%u,%u,%llx,%llx", &sourceId, type, &length, &read,
                              &v, &t, &vp, &ip) == 8, "invalid control row");
            if (sourceId != id || std::strcmp(tag, type) || length != size || read != size || v != m.points.size() ||
                t != m.indices.size()/3 || vp != points.value || ip != indices.value)
                throw std::runtime_error("geometry differs at record " + std::to_string(id));
        }
        ++matched;
        vertices += m.points.size();
        triangles += m.indices.size()/3;
    }
    check(matched && (!control || !std::getline(reference, line)), "incomplete geometry comparison");
    std::cout << "meshes=" << matched << " vertices=" << vertices << " triangles=" << triangles
              << " reference=" << bool(control) << '\n';
}
} // namespace

int main(int argc, char **argv)
{
    try {
        testPack();
        if (argc > 1) testAssets(argv[1], argc > 2 ? argv[2] : nullptr);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
