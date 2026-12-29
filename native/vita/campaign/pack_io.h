#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace dao::vita::campaign::binary {
// The replay stores no process pointers, compiler layouts or installation
// paths. Lengths and integers are little endian, floats use IEEE-754 bits.
using Bytes = std::vector<std::uint8_t>;
constexpr size_t maximumSize = 8u << 20;
static_assert(sizeof(unsigned) == 4 && sizeof(float) == 4);
inline void require(bool valid)
{
    if (!valid) throw std::runtime_error("Malformed campaign replay pack");
}

struct Writer {
    Bytes bytes;
    void number(unsigned v)
    {
        for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(std::uint8_t(v >> shift));
    }
    void scalar(float value)
    {
        unsigned raw;
        std::memcpy(&raw, &value, 4);
        number(raw);
    }
    template<class T> void count(const T &values)
    {
        require(values.size() <= maximumSize);
        number(unsigned(values.size()));
    }
    template<class T> void write(const T &values)
    {
        count(values);
        bytes.insert(bytes.end(), values.begin(), values.end());
        require(bytes.size() <= maximumSize);
    }
};

struct Reader {
    const Bytes &bytes;
    size_t pos{};
    unsigned number()
    {
        require(bytes.size() - pos >= 4);
        unsigned value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8) value |= unsigned(bytes[pos++]) << shift;
        return value;
    }
    float scalar()
    {
        const auto raw = number();
        float value;
        std::memcpy(&value, &raw, 4);
        require(std::isfinite(value));
        return value;
    }
    unsigned count(unsigned limit, unsigned minimum = 0)
    {
        const auto value = number();
        require(minimum <= value && value <= limit);
        return value;
    }
    template<class T> T read(unsigned limit)
    {
        const auto size = count(limit);
        require(size <= bytes.size() - pos);
        const size_t begin = pos;
        pos += size;
        return T(bytes.begin() + begin, bytes.begin() + pos);
    }
    std::string text()
    {
        auto value = read<std::string>(128);
        for (unsigned char c : value) require(c >= 32 && c < 127);
        return value;
    }
};
} // namespace dao::vita::campaign::binary
