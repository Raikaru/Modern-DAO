#pragma once

#include <array>
#include <cstdint>

// CRC-32 is the only zlib operation used by the converter and tree cache.
// Use the same reflected polynomial and byte order as the .dav loader.
inline std::uint32_t crc32(std::uint32_t seed, const void *data, std::size_t length)
{
    static constexpr auto lookup = [] {
        std::array<std::uint32_t,256> table{};
        for (unsigned i = 0; i < table.size(); ++i) {
            auto x = std::uint32_t(i);
            for (int bit = 0; bit < 8; ++bit) x = (x >> 1) ^ ((x & 1) ? 0xedb88320u : 0u);
            table[i] = x;
        }
        return table;
    }();
    std::uint32_t value = ~seed;
    auto p = static_cast<const std::uint8_t *>(data);
    for (std::size_t i = 0; i < length; ++i)
        value = lookup[(value ^ p[i]) & 255] ^ (value >> 8);
    return ~value;
}
