// No Vita runtime or game assets required. The synthetic file has the
// same tightly packed texture section as a DAV archive.
#include "cache.h"
#include "layout.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>

namespace {
using namespace dao::vita;
using namespace dao::vita::texture_cache;
using Clock = std::chrono::steady_clock;
constexpr unsigned KiB = 1024;

void require(bool value, const char *message)
{
    if (!value) throw std::runtime_error(message);
}

template<class F>
void rejects(F attempt)
{
    try {
        attempt();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("Invalid texture input accepted");
}

struct File {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("dao-textures-" + std::to_string(Clock::now().time_since_epoch().count()) + ".dav");
    Header h;
    std::vector<Texture> textures;
    std::vector<std::uint8_t> bytes;

    ~File()
    {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }

    void add(unsigned w, unsigned height, unsigned format, bool chain = true)
    {
        Texture t{w, height, format, 0, unsigned(bytes.size()), 0};
        for (;;) {
            ++t.levels;
            t.bytes += level(w, height, format).size();
            if (!chain || (w == 1 && height == 1)) break;
            w = std::max(1u, w / 2);
            height = std::max(1u, height / 2);
        }
        for (unsigned i = 0; i < t.bytes; ++i)
            bytes.push_back(std::uint8_t(37 * i + i / 67 + 91 * textures.size()));
        textures.push_back(t);
        h.textures = unsigned(textures.size());
        h.textureBytes = unsigned(bytes.size());
    }

    Prepared load(unsigned budget)
    {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char *>(&h), sizeof(h));
        out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
        out.close();
        require(bool(out), "Could not create test file");
        return prepare(path.string(), sizeof(h), h, textures, budget);
    }

    void verify(unsigned id, const Texture &selected, const std::vector<std::uint8_t> &pool) const
    {
        auto source = textures[id];
        while (source.levels > selected.levels) source = smaller(source);
        require(selected.width == source.width && selected.height == source.height &&
                selected.format == source.format && selected.bytes == source.bytes &&
                selected.levels == source.levels, "Wrong mip chain");
        require(selected.offset % 16 == 0 && selected.offset + selected.bytes <= pool.size(), "Pool overflow");
        std::vector<std::uint8_t> reference(selected.bytes);
        swizzle(source, bytes.data() + source.offset, reference.data());
        require(std::equal(reference.begin(), reference.end(), pool.begin() + selected.offset), "Wrong texels");
    }
};

template<class F>
void until(F view)
{
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (!view()) {
        require(Clock::now() < deadline, "Texture read did not complete");
        std::this_thread::yield();
    }
}

void avatarTexture()
{
    File file;
    // Three streamed surfaces leave room to promote one 512 x 512
    // source while the separate 256 x 256 avatar is pinned at full size.
    for (int i=0; i<3; ++i) file.add(512,512,bc1);
    const unsigned budget = 256*KiB;
    file.load(budget);
    const auto bytes = file.bytes.size();
    file.add(256,256,bc1);
    std::vector<std::uint8_t> hero(file.bytes.begin()+bytes,file.bytes.end());
    const auto prepareScene = [&] {
        return prepare(file.path.string(),sizeof(Header),file.h,file.textures,budget,hero);
    };
    auto p = prepareScene();
    require(p.attachedBytes==hero.size() && p.tails.back().width==256 &&
            p.tails.front().width<512 && p.poolBytes<=budget,"Avatar texture residency");
    std::vector<std::uint8_t> pool(p.poolBytes);
    Cache cache(p,pool.data(),unsigned(pool.size()));
    unsigned n = 0;
    until([&] {
        cache.begin(n++%2);
        cache.request(0,500,false);
        cache.request(3,10,true);
        cache.submit();
        file.verify(3,cache.binding(3),pool);
        return cache.binding(0).width==512;
    });
    require(cache.stats().loads==1 && !cache.stats().errors,"Wrong avatar texture source");
    file.verify(0,cache.binding(0),pool);
    p.tails.back() = smaller(p.tails.back());
    rejects([&] { Cache invalid(p,pool.data(),unsigned(pool.size())); });
    --file.textures.back().offset;
    rejects(prepareScene);
}

void eviction()
{
    File file;
    for (int i = 0; i < 4; ++i) file.add(512, 512, bc1);
    auto p = file.load(300 * KiB);
    require(p.poolBytes == 256 * KiB && p.tails.front().width == 128, "Budget rounding");
    std::vector<std::uint8_t> pool(p.poolBytes);
    Cache cache(p, pool.data(), unsigned(pool.size()));
    const auto metadata = cache.metadataBytes();
    require(metadata >= 4*sizeof(Texture) && metadata < pool.size(), "Invalid texture metadata size");
    p = {}; // The loader's staging data is discarded immediately.
    auto view = [&](unsigned slot, unsigned character) {
        cache.begin(slot);
        for (unsigned i = 0; i < 4; ++i) cache.request(i, 100.f * i, i == character);
        cache.request(3, 10, false);
        cache.submit();
        require(cache.metadataBytes() == metadata, "Texture tables grew during streaming");
        require(cache.stats().visible == 4, "Duplicate material counted twice");
        for (unsigned i = 0; i < 4; ++i) file.verify(i, cache.binding(i), pool);
        return cache.binding(character).width == 512;
    };
    unsigned n = 0;
    until([&] { return view(n++ % 2, 0); });
    for (unsigned i = 0; i < 8; ++i) require(view(i % 2, 0), "Stable view churn");
    require(cache.stats().loads == 1 && cache.stats().full == 1, "Unexpected full set");
    const Texture old = cache.binding(0);
    require(!view(0, 1) && cache.stats().evictions == 0 && !cache.stats().pending,
            "Evicted an in-flight texture");
    file.verify(0, old, pool);
    n = 1;
    until([&] { return view(n++ % 2, 1); });
    require(cache.stats().evictions == 1 && cache.stats().loads == 2, "No reclamation");

    // Small changes in projected size keep the current resident. Once the
    // other material is clearly larger it may displace the original.
    auto pan = [&](float pixels) {
        cache.begin(n++ % 2);
        cache.request(1, 100, false);
        cache.request(2, pixels, false);
        cache.submit();
        return cache.binding(2).width == 512;
    };
    for (unsigned i = 0; i < 8; ++i)
        require(!pan(120) && cache.binding(1).width == 512, "Missing priority hysteresis");
    until([&] { return pan(200); });
    file.verify(2, cache.binding(2), pool);
}

void largeChains()
{
    File file;
    file.add(1024, 256, rgba8);
    file.add(256, 1024, rgba8);
    file.add(64, 128, bc3);
    for (const auto budget : {2048 * KiB, 8192 * KiB}) {
        auto p = file.load(budget);
        std::vector<std::uint8_t> pool(p.poolBytes);
        Cache cache(p, pool.data(), unsigned(pool.size()));
        unsigned n = 0;
        for (unsigned id = 0; id < 3; ++id) {
            until([&] {
                cache.begin(n++ % 2);
                cache.request(id, 200, false);
                cache.submit();
                return cache.stats().full == 1;
            });
            file.verify(id, cache.binding(id), pool);
        }
        if (budget > file.bytes.size())
            require(cache.stats().stagingBytes == 0 && cache.stats().loads == 0 &&
                    p.poolBytes < budget, "Area that fits started a worker");
    }
    // An image larger than the detail pool should be promoted only to
    // the best chain that fits. This must never be counted as full.
    auto p = file.load(512 * KiB);
    std::vector<std::uint8_t> pool(p.poolBytes);
    Cache cache(p, pool.data(), unsigned(pool.size()));
    unsigned n = 0;
    until([&] {
        cache.begin(n++ % 2);
        cache.request(0, 500, false);
        cache.submit();
        return cache.stats().loads != 0;
    });
    require(!cache.stats().full && cache.binding(0).width == 512, "Oversized promotion");
    file.verify(0, cache.binding(0), pool);

    // Exercise teardown with outstanding reads into the caller-owned pool.
    for (int i = 0; i < 4; ++i) {
        std::vector<std::uint8_t> other(p.poolBytes);
        Cache temporary(p, other.data(), unsigned(other.size()));
        temporary.begin(0);
        temporary.request(0, 500, false);
        temporary.submit();
        require(temporary.stats().pending == 1, "No pending read on teardown");
    }
}

void failures()
{
    File file;
    file.add(512, 512, bc1);
    file.add(512, 512, bc3);
    constexpr unsigned budget = 256 * KiB;
    rejects([&] { file.load(budget - 1); });
    ++file.textures[0].bytes;
    rejects([&] { file.load(budget); });
    --file.textures[0].bytes;
    file.textures[0].width = 4096;
    rejects([&] { file.load(budget); });
    file.textures[0].width = 512;
    auto p = file.load(budget);
    std::vector<std::uint8_t> pool(p.poolBytes);
    rejects([&] { Cache cache(p, pool.data(), unsigned(pool.size() - 1)); });
    Cache cache(p, pool.data(), unsigned(pool.size()));
    std::filesystem::resize_file(file.path, sizeof(Header));
    unsigned n = 0;
    until([&] {
        cache.begin(n++ % 2);
        cache.request(0, 500, false);
        cache.submit();
        return cache.stats().errors != 0;
    });
    require(cache.stats().full == 0 && !cache.stats().pending, "Short read promoted");
    file.verify(0, cache.binding(0), pool);

    File oversized;
    oversized.add(512, 512, rgba8, false);
    rejects([&] { oversized.load(budget); });
}
} // namespace

int main()
{
    try {
        avatarTexture();
        eviction();
        largeChains();
        failures();
        std::puts("Texture cache checks passed");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Texture cache check failed. %s\n", error.what());
        return 1;
    }
}
