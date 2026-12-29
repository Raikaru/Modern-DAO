#pragma once

#include <cstdint>

namespace dao::vita::gxm {
// A pose can outlive its lighting. One frame can still be reading a
// shared vertex copy while the next frame writes a different color copy.
class PoseCopies {
public:
    void retire(unsigned slot) { reader[slot] = none; }

    template<class Pack>
    unsigned bind(unsigned slot, unsigned preferred, std::uint32_t pose, Pack pack)
    {
        unsigned index = preferred;
        if (pose && revision[index] != pose && revision[index^1] == pose) index ^= 1;
        if (!pose || revision[index] != pose) {
            if (reader[slot^1] == index) index ^= 1;
            revision[index] = 0;
            pack(index);
            revision[index] = pose;
        }
        reader[slot] = index;
        return index;
    }

private:
    static constexpr unsigned none = 2;
    unsigned reader[2] = {none,none};
    std::uint32_t revision[2] = {};
};
} // namespace dao::vita::gxm
