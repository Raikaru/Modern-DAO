#pragma once

#include "journal.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dao::vita::adventure::checkpoint {
namespace wire {
using Byte = std::uint8_t;
constexpr unsigned headerBytes = 512, checksumBytes = 4, pageBytes = 4096;
constexpr unsigned maxPayload = maxFileBytes-headerBytes-checksumBytes;
constexpr unsigned maxRecord = 48; // area event is longest at 39 bytes
constexpr unsigned noRun = ~0u;
constexpr Byte repeat = 0x40, pause = 0x41, key = 0x42, use = 0x43, attack = 0x44, transition = 0x45;
using Header = std::array<Byte,headerBytes>;
static_assert(sizeof(float) == 4 && sizeof(unsigned) == 4);

struct FormatError : std::runtime_error {
    FormatError() : std::runtime_error("Invalid campaign checkpoint") {}
};
inline void require(bool ok) { if (!ok) throw FormatError(); }

inline unsigned bits(float value)
{
    unsigned raw;
    std::memcpy(&raw,&value,4);
    return raw;
}
struct Writer {
    Byte *data;
    unsigned size, pos{};
    void byte(unsigned v)
    {
        require(pos < size && v <= 255);
        data[pos++] = Byte(v);
    }
    void word(unsigned v)
    {
        for (unsigned i = 0; i < 32; i += 8) byte(Byte(v >> i));
    }
    void text(std::string_view text)
    {
        require(text.size() <= 255);
        byte(unsigned(text.size()));
        for (unsigned char ch : text) byte(ch);
    }
};
struct Reader {
    const Byte *data;
    unsigned size, pos{};
    Byte byte()
    {
        require(pos < size);
        return data[pos++];
    }
    bool flag()
    {
        auto value = byte();
        require(value < 2);
        return value != 0;
    }
    unsigned word()
    {
        unsigned v = 0;
        for (unsigned i = 0; i < 32; i += 8) v |= unsigned(byte()) << i;
        return v;
    }
    float scalar()
    {
        const auto v = word();
        float result;
        std::memcpy(&result,&v,4);
        return result;
    }
    std::string text()
    {
        const auto length = byte();
        require(length <= size-pos);
        pos += length;
        return std::string(reinterpret_cast<const char *>(data+pos-length),length);
    }
};

// Appending to a long journal never reallocates or copies earlier pages.
struct Pages {
    std::vector<std::unique_ptr<Byte[]>> blocks;
    unsigned size{};
    void append(const Byte *source,unsigned count);
    void copy(unsigned at,Byte *dest,unsigned count) const;
    void word(unsigned at,unsigned value);
};
struct Counts {
    unsigned events{}, ticks{};
};
struct Tail {
    Controls controls;
    bool tick{};
    unsigned run{noRun};
};
void validate(const Identity &identity,const std::optional<creation::Draft> &draft);
unsigned decode(Reader &,Controls &previous,Event &event); // number of equivalent actions
} // namespace wire

struct Journal::Data {
    Identity identity;
    std::optional<creation::Draft> draft;
    wire::Pages pages;
    wire::Tail tail;
    wire::Counts count;
    unsigned legacyTicks{};
    bool overflowed{};
    void append(const wire::Writer &record);
    void limit(bool exceeded);
};
} // namespace dao::vita::adventure::checkpoint
