#pragma once

#include "../format.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace dao::vita::texture_cache {
// The area loader reads only resident mip chains. Texture::offset refers
// to the destination pool for tails, and to the DAV payload for originals.
struct Prepared {
    std::string path;
    std::uint32_t textureOffset = 0, textureBytes = 0, budgetBytes = 0, poolBytes = 0;
    // Optional character textures occupy a logical suffix. They are
    // loaded once, swizzled and kept in the same bounded resident pool.
    std::uint32_t attachedBytes = 0;
    std::vector<Texture> originals, tails;
    std::vector<std::uint8_t> resident;
    explicit operator bool() const { return poolBytes != 0; }
};

Prepared prepare(const std::string &davPath, std::uint32_t textureOffset, const Header &,
                 const std::vector<Texture> &, std::uint32_t budgetBytes,
                 const std::vector<std::uint8_t> &attached = {});

struct Stats {
    // Bytes, including alignment. poolBytes includes the permanent tails.
    std::uint32_t budgetBytes = 0, poolBytes = 0, tailBytes = 0, stagingBytes = 0;
    // Unique textures in the most recently submitted view and queued reads.
    std::uint32_t visible = 0, full = 0, pending = 0;
    // Cumulative for this upload. readBytes includes initial tail reads.
    std::uint64_t readBytes = 0, loads = 0, evictions = 0, errors = 0;
};

// The caller owns the mapped pool. It must outlive this object and all
// GPU reads. A view can only begin after its slot's previous fence retires.
class Cache {
public:
    Cache(const Prepared &, std::uint8_t *pool, std::uint32_t capacity);
    ~Cache();
    Cache(const Cache &) = delete;
    Cache &operator=(const Cache &) = delete;

    void begin(unsigned slot);
    void request(unsigned texture, float projectedPixels, bool character);
    void submit();
    const Texture &binding(unsigned texture) const;
    Stats stats() const;
    std::uint64_t metadataBytes() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace dao::vita::texture_cache
