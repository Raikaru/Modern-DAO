#pragma once
#include <array>
#include <cstdint>

namespace dao::vita::adventure {
// Replay counterpart of Core/RandomGenerator.cpp. This is the game's
// four-word simulation state, *after* seeding. It is copied to stage a
// transaction so that a failed load cannot consume the next input.
struct GameRandom {
    using State = std::array<std::uint32_t,4>;
    State state;
    std::uint32_t next()
    {
        constexpr State degree{31,29,28,25}, first{6,2,13,3}, last{20,12,7,15};
        std::uint32_t word=0;
        for (unsigned i=0; i<4; ++i) {
            const auto old=state[i];
            const auto mask=~std::uint32_t(0) << (32-degree[i]);
            state[i]=(((old << first[i]) ^ old) >> (degree[i]-last[i])) ^ ((old & mask) << last[i]);
            word ^= state[i];
        }
        return word;
    }
};
} // namespace dao::vita::adventure
