#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dao::port
{
// A compact index into a larger array. The caller owns the slots and
// serializes writes. Bit order preserves traversal order, including after
// a removed object has been replaced by the last slot in the array.
class ActiveSlots
{
    using Word = std::uint64_t;
    std::vector<Word> words;

  public:
    void reserve(std::size_t count) { words.reserve((count + 63) / 64); }
    void set(std::size_t slot, bool active = true)
    {
        const auto index = slot / 64;
        const auto bit = Word(1) << (slot % 64);
        if (active)
        {
            if (index >= words.size())
                words.resize(index + 1);
            words[index] |= bit;
        }
        else if (index < words.size())
            words[index] &= ~bit;
    }

    // Read the next word afresh after visiting an animation node. A callback
    // may stop a clip or schedule one farther along in the same tree.
    std::size_t next(std::size_t first = 0) const
    {
        auto index = first / 64;
        if (index < words.size())
        {
            auto bits = words[index] & (~Word(0) << (first % 64));
            for (;;)
            {
                if (bits)
                    return 64 * index + __builtin_ctzll(bits);
                if (++index == words.size())
                    break;
                bits = words[index];
            }
        }
        return std::size_t(-1);
    }

    // Faster traversal for a read-only snapshot under the scene lock.
    template <class Visit> void each(Visit visit) const
    {
        for (std::size_t i = 0; i < words.size(); ++i)
            for (auto bits = words[i]; bits; bits &= bits - 1)
                visit(i * 64 + __builtin_ctzll(bits));
    }
};
} // namespace dao::port
