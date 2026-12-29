// Optional full-installation test. Compile from the caller's local archives
// in memory, emitting only aggregate counts. Never stage assets in the build.
#include "program.h"
#include "early_depth.h"
#include "data/resources.h"
#include <cstdio>
#include <cstring>

#ifdef DAO_VALIDATE_SPIRV
#include <spirv-tools/libspirv.hpp>
#endif

using namespace dao::gfx::game;

int main(int argc, char **argv)
try {
    if (argc != 2) throw std::invalid_argument("Expected a PC install root");
    const dao::data::Installation game(argv[1]);
    unsigned vs = 0, ps = 0, variants = 0;
#ifdef DAO_VALIDATE_SPIRV
    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
    constexpr bool validate = true;
#else
    constexpr bool validate = false;
#endif
    auto check = [&](const auto &code) {
        if (code.size() < 5 || code[0] != 0x07230203) throw std::runtime_error("Invalid SPIR-V header");
#ifdef DAO_VALIDATE_SPIRV
        if (!validator.Validate(code)) throw std::runtime_error("SPIR-V validation failed");
#endif
        ++variants;
    };
    for (auto &name : game.list("", ".fxo")) {
        auto bytes = game.read(name);
        if (bytes.empty() || bytes.size() % sizeof(std::uint32_t)) throw std::runtime_error("Shader size");
        std::vector<std::uint32_t> words(bytes.size() / sizeof(std::uint32_t));
        std::memcpy(words.data(), bytes.data(), bytes.size());
        Program program(words.data(), words.size());
        check(program.compile(nullptr));
        if (program.vertex) ++vs;
        else {
            ++ps;
            ShaderOptions options;
            options.colors = 1;
            auto code = program.compile(nullptr, options);
            check(code);
            if (enableEarlyDepth(code, DepthTests::write) || enableEarlyDepth(code, DepthTests::readOnly))
                check(code);
        }
    }
    if (!vs || !ps) throw std::runtime_error("Expected both shader stages");
    std::printf("vertex=%u pixel=%u variants=%u spirv_tools=%s\n", vs, ps, variants, validate ? "yes" : "no");
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "Campaign shader test: %s\n", e.what());
    return 1;
}
