// Synthetic four-vertex PC cloth mesh. The test does not read game files.
#include "../probes/phys_common.h"
#include "Physics/LegacyCloth.h"
#include <array>

namespace C = Physics::LegacyCloth;
using namespace physics_test;
using Buffer = std::array<unsigned char, 104>;

static void word(Buffer &dst, unsigned at, NxU32 value)
{
    std::memcpy(dst.data() + at, &value, 4);
}

static void rejects(const Buffer &input, size_t length)
{
    Stream output;
    check(!C::Cook(input.data(), length, output) && output.data.empty(),
          "Unexpected cooking of an incomplete or unsupported cloth record");
}

static void test(Engine &engine)
{
    Buffer src{};
    std::memcpy(src.data(), "NXS\001CLTH", 8);
    word(src, 8, 3);
    word(src, 12, 1);
    word(src, 24, 4);
    const float vertices[] = {0,0,0, 1,0,0, 1,1,0, 0,1,0};
    std::memcpy(src.data() + 28, vertices, sizeof(vertices));
    word(src, 76, 2);
    const NxU32 indices[] = {0,1,2, 0,2,3};
    std::memcpy(src.data() + 80, indices, sizeof(indices));
    Stream output;
    check(C::Cook(src.data(), src.size(), output), "Cooking a valid v3 cloth prefix");
    auto *mesh = engine.sdk->createClothMesh(output);
    NxClothMeshDesc desc;
    check(mesh && mesh->saveToDesc(desc) && desc.numVertices == 4 && desc.numTriangles == 2,
          "Opening a cooked v3 cloth prefix");
    engine.sdk->releaseClothMesh(*mesh);

    for (size_t n = 0; n < src.size(); ++n)
        rejects(src, n);
    for (unsigned offset : {0, 4, 8, 12, 16, 20, 24, 28, 72, 76, 80, 100}) {
        auto invalid = src;
        word(invalid, offset, UINT32_MAX);
        rejects(invalid, invalid.size());
    }
    auto invalid = src;
    word(invalid, 100, 4); // first out-of-range vertex
    rejects(invalid, invalid.size());
    invalid = src;
    word(invalid, 76, 0);
    rejects(invalid, invalid.size());
    invalid = src;
    word(invalid, 20, 0xbf800000); // negative welding distance
    rejects(invalid, invalid.size());
    check(!engine.diagnostics.messages, "SDK error in cloth test");
}

int main()
{
    try {
        Engine engine;
        test(engine);
        std::puts("Valid cloth and 119 invalid inputs passed");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
